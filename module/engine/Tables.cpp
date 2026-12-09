#include "Tables.h"

#include "dsp/BuiltInTables.h"
#include "dsp/SpectralWarp.h"
#include "dsp/TableFactory.h"
#include "dsp/Wavetable.h"
#include "dsp/WavetableDoc.h"

#include <algorithm>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <condition_variable>
#include <chrono>
#include <deque>
#include <tuple>

namespace ilm::Tables
{
namespace
{
constexpr int numIlanaUserSlots = 256; // IlanaSynthAudioProcessor::numUserSlots

struct Store
{
    std::vector<std::atomic<const Wavetable*>> slots;
    std::mutex buildLock;
    std::map<std::string, std::unique_ptr<Wavetable>> byData;
    Store() : slots ((size_t) (TableFactory::getNumFactoryTables() + BuiltInTables::count())) {}
    // Tables live as long as the process: a box may still hold one while a
    // plan retires, so they are never freed.
};

Store& store()
{
    static Store s;
    return s;
}

// Spectral copies: a worker builds what the audio thread asks for; built
// copies are kept for the process's life (the audio thread holds plain
// pointers), one per (table, mode, step, blend).
class Spectral
{
public:
    using Key = std::tuple<const Wavetable*, int, int, bool>;

    void shutdown()
    {
        {
            const std::lock_guard<std::mutex> l (lock);
            quit = true;
        }
        wake.notify_all();
        // Not a join: this runs while the library unloads, where a thread that
        // still has to exit can't finish. Give it a moment, then let it go.
        if (! worker.joinable()) return;
        for (int i = 0; i < 100 && ! finished.load(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (2));
        worker.detach();
    }

    const Wavetable* get (const Key& key)
    {
        if (synchronous.load())
        {
            const std::lock_guard<std::mutex> l (lock);
            if (auto it = built.find (key); it != built.end()) return it->second.get();
            return (built[key] = build (key)).get();
        }
        // The audio thread never waits: a busy lock is a miss this time.
        std::unique_lock<std::mutex> l (lock, std::try_to_lock);
        if (! l.owns_lock()) return nullptr;
        if (auto it = built.find (key); it != built.end()) return it->second.get();
        if (std::find (wanted.begin(), wanted.end(), key) == wanted.end() && wanted.size() < 64)
        {
            wanted.push_back (key); // (preallocated: see the constructor)
            start();
            wake.notify_one();
        }
        return nullptr;
    }

    std::atomic<bool> synchronous { false };

    Spectral() { wanted.reserve (64); }

private:
    static std::unique_ptr<Wavetable> build (const Key& key)
    {
        const auto& [base, mode, step, blend] = key;
        std::unique_ptr<Wavetable> warped;
        if (mode > SpectralWarp::Off) warped = SpectralWarp::warpTable (*base, mode, (float) step / 63.0f);
        if (blend)
            if (auto b = Wavetable::makeSpectralBlend (warped != nullptr ? *warped : *base)) return b;
        return warped;
    }

    void start()
    {
        if (started) return;
        started = true;
        worker = std::thread ([this]
        {
            run();
            finished.store (true); // (the last touch of this object)
        });
    }

    void run()
    {
        for (;;)
        {
            Key key;
            {
                std::unique_lock<std::mutex> l (lock);
                wake.wait (l, [this] { return quit || ! wanted.empty(); });
                if (quit) return;
                key = wanted.front();
            }
            auto table = build (key);
            const std::lock_guard<std::mutex> l (lock);
            wanted.erase (std::find (wanted.begin(), wanted.end(), key));
            built[key] = std::move (table);
        }
    }

    std::mutex lock;
    std::condition_variable wake;
    std::vector<Key> wanted;
    std::map<Key, std::unique_ptr<Wavetable>> built;
    std::thread worker;
    bool started = false, quit = false;
    std::atomic<bool> finished { false };
};

Spectral& spectralStore()
{
    // Heap-allocated and never freed: a worker still running after the shutdown
    // wait must not touch a destroyed map or mutex. The guard only stops it.
    static Spectral* s = new Spectral;
    struct Guard { Spectral* sp; ~Guard() { sp->shutdown(); } };
    static Guard guard { s };
    return *s;
}
} // namespace

int count() { return (int) store().slots.size(); }
int numFactory() { return TableFactory::getNumFactoryTables(); }

std::vector<std::string> names()
{
    std::vector<std::string> out;
    for (auto& n : TableFactory::getFactoryTableNames()) out.push_back (n.toStdString());
    for (int i = 0; i < BuiltInTables::count(); ++i)
        out.push_back ((BuiltInTables::group (i) + " / " + BuiltInTables::name (i)).toStdString());
    return out;
}

int fromIlanaChoice (int choice)
{
    const int f = numFactory();
    if (choice < f) return std::max (0, choice);
    if (choice < f + numIlanaUserSlots) return -1;
    return std::min (count() - 1, f + choice - f - numIlanaUserSlots);
}

void warm (int index)
{
    auto& s = store();
    if (index < 0 || index >= (int) s.slots.size()) return;
    if (s.slots[(size_t) index].load (std::memory_order_acquire) != nullptr) return;
    const std::lock_guard<std::mutex> lock (s.buildLock);
    if (s.slots[(size_t) index].load (std::memory_order_acquire) != nullptr) return;
    if (index >= numFactory())
    {
        s.slots[(size_t) index].store (BuiltInTables::build (index - numFactory()), std::memory_order_release);
        return;
    }
    auto table = std::make_unique<Wavetable>();
    table->buildFromFrames (TableFactory::generate (index));
    s.slots[(size_t) index].store (table.release(), std::memory_order_release);
}

const Wavetable* get (int index)
{
    auto& s = store();
    if (index < 0 || index >= (int) s.slots.size()) return nullptr;
    return s.slots[(size_t) index].load (std::memory_order_acquire);
}

const Wavetable* fromData (const std::string& data)
{
    if (data.empty()) return nullptr;
    auto& s = store();
    const std::lock_guard<std::mutex> lock (s.buildLock);
    if (auto it = s.byData.find (data); it != s.byData.end()) return it->second.get();
    std::unique_ptr<Wavetable> table;
    const juce::String text (data);
    if (text.startsWith ("doc:"))
    {
        juce::MemoryOutputStream decoded;
        if (juce::Base64::convertFromBase64 (decoded, text.substring (4)))
            if (auto xml = juce::parseXML (decoded.toString()))
            {
                WavetableDoc doc;
                juce::String notice;
                if (WavetableDoc::fromValueTree (juce::ValueTree::fromXml (*xml), doc, notice) && doc.getNumFrames() > 0)
                {
                    table = std::make_unique<Wavetable>();
                    table->buildFromFrames (doc.frames);
                }
            }
    }
    else if (juce::File::isAbsolutePath (text) && juce::File (text).existsAsFile())
    {
        table = std::make_unique<Wavetable>();
        if (! table->loadFromFile (juce::File (text))) table.reset();
    }
    if (table == nullptr) return nullptr;
    return (s.byData[data] = std::move (table)).get();
}

const Wavetable* spectral (const Wavetable* base, int mode, int step, bool blend)
{
    if (base == nullptr || (mode <= 0 && ! blend)) return base;
    return spectralStore().get ({ base, mode, std::clamp (step, 0, 63), blend });
}

void setSpectralSynchronous (bool synchronous) { spectralStore().synchronous = synchronous; }
bool spectralSynchronous() { return spectralStore().synchronous.load(); }
} // namespace ilm::Tables
