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

// Whether the calling (audio) thread builds spectral copies and tables on the
// spot: set per block by an offline render, per thread so that one instance's
// bounce never makes another instance's live thread block.
thread_local bool synchronousHere = false;

// Spectral copies: a worker builds what the audio thread asks for, one per
// (table, mode, step, blend). The audio thread asks every block it uses a
// copy and holds the pointer only for that block, so a copy nobody has asked
// for in a long while is retired by the worker once the cache is past its
// budget, and freed (on the worker) only after a further grace period.
class Spectral
{
public:
    static constexpr size_t budget = 96;     // entries kept before idle ones are retired
    static constexpr int64_t idleMs = 120000; // unasked this long = idle
    static constexpr int64_t graceMs = 60000; // retired this long before it is freed

    static int64_t nowMs()
    {
        return (int64_t) std::chrono::duration_cast<std::chrono::milliseconds> (std::chrono::steady_clock::now().time_since_epoch()).count();
    }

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

    // Message thread: have the worker running before the audio thread asks.
    void ensureStarted()
    {
        const std::lock_guard<std::mutex> l (lock);
        start();
    }

    const Wavetable* get (const Key& key)
    {
        if (synchronousHere)
        {
            const std::lock_guard<std::mutex> l (lock);
            if (auto it = built.find (key); it != built.end())
            {
                it->second.used = nowMs();
                return it->second.table.get();
            }
            auto& e = built[key];
            e.table = build (key);
            e.used = nowMs();
            return e.table.get();
        }
        // The audio thread never waits: a busy lock is a miss this time.
        std::unique_lock<std::mutex> l (lock, std::try_to_lock);
        if (! l.owns_lock()) return nullptr;
        if (auto it = built.find (key); it != built.end())
        {
            it->second.used = nowMs();
            return it->second.table.get();
        }
        if (std::find (wanted.begin(), wanted.end(), key) == wanted.end() && wanted.size() < 64)
        {
            wanted.push_back (key); // (preallocated: see the constructor)
            if (started) wake.notify_one(); // (the worker is started off the audio thread: see ensureStarted)
        }
        return nullptr;
    }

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

    void start() // (lock held)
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
                wake.wait_for (l, std::chrono::seconds (5), [this] { return quit || ! wanted.empty(); });
                if (quit) return;
                sweep();
                if (wanted.empty()) continue;
                key = wanted.front();
            }
            auto table = build (key);
            const std::lock_guard<std::mutex> l (lock);
            wanted.erase (std::find (wanted.begin(), wanted.end(), key));
            auto& e = built[key];
            // An offline render may have built this copy itself meanwhile and
            // be reading it (Freeze right after live playing): keep that one.
            if (e.table == nullptr) e.table = std::move (table);
            e.used = nowMs();
        }
    }

    // Worker, lock held. Frees what has sat retired past the grace period, and
    // retires idle entries (and copies made from them) while over budget.
    void sweep()
    {
        const int64_t now = nowMs();
        retired.erase (std::remove_if (retired.begin(), retired.end(), [now] (const Retired& r) { return now - r.at > graceMs; }), retired.end());
        if (built.size() <= budget) return;
        std::vector<const Wavetable*> gone;
        for (auto it = built.begin(); it != built.end() && built.size() > budget;)
        {
            if (now - it->second.used > idleMs && it->second.table != nullptr)
            {
                gone.push_back (it->second.table.get());
                retired.push_back ({ std::move (it->second.table), now });
                it = built.erase (it);
            }
            else ++it;
        }
        // (a copy made from a retired one is keyed by its address: drop it too)
        for (auto it = built.begin(); it != built.end();)
            if (std::find (gone.begin(), gone.end(), std::get<0> (it->first)) != gone.end())
            {
                if (it->second.table != nullptr) retired.push_back ({ std::move (it->second.table), now });
                it = built.erase (it);
            }
            else ++it;
    }

    std::mutex lock;
    std::condition_variable wake;
    std::vector<Key> wanted;
    struct Entry { std::unique_ptr<Wavetable> table; int64_t used = 0; };
    struct Retired { std::unique_ptr<Wavetable> table; int64_t at; };
    std::map<Key, Entry> built;
    std::vector<Retired> retired;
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
    startWorkers();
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

void setSpectralSynchronous (bool synchronous) { synchronousHere = synchronous; }
bool spectralSynchronous() { return synchronousHere; }
void startWorkers() { spectralStore().ensureStarted(); }
} // namespace ilm::Tables
