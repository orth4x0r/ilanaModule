#include "Capture.h"

#include "dsp/SamplePlayer.h"
#include "dsp/Wavetable.h"

#include <array>
#include <atomic>
#include <chrono>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace ilm::Capture
{
namespace
{
// A take and whether a recorder is writing it.
struct Take : SampleData
{
    std::atomic<bool> claimed { false };
};

// Which takes are the latest and the one before (-1: none), swapped as one.
struct Published
{
    std::int16_t current = -1, previous = -1;
    bool holds (int index) const { return index == current || index == previous; }
};

struct Slot
{
    static constexpr int numTakes = 4; // the two published, and two recorders'
    // The takes are never freed (a recorder or a Sampler may still hold one):
    // growing swaps in new ones and keeps the old in `owned`.
    std::array<std::atomic<Take*>, numTakes> takes {};
    std::vector<std::unique_ptr<Take>> owned; // under the store's lock
    std::atomic<int> capacity { 0 };
    std::atomic<Published> published { Published {} };
    std::atomic<std::uint32_t> version { 0 };
    std::atomic<const Wavetable*> table { nullptr };
    std::uint32_t tableVersion = 0;        // worker only
    std::deque<std::unique_ptr<Wavetable>> tables; // worker only (and buildTableNow, under the lock)
};

struct Store
{
    std::array<Slot, numSlots> slots;
    std::mutex lock; // prepareSlot and the table builds
    std::thread worker;
    std::atomic<bool> running { false }, finished { false };
    // Not a join: this runs while the library unloads, where a thread that
    // still has to exit can't finish. Give it a moment, then let it go.
    void shutdown()
    {
        running = false;
        if (! worker.joinable()) return;
        for (int i = 0; i < 100 && ! finished.load(); ++i) std::this_thread::sleep_for (std::chrono::milliseconds (2));
        worker.detach();
    }
};

Store& store()
{
    // Heap-allocated and never freed: a worker that outlives the shutdown wait
    // below must not touch a destroyed Store. The guard only stops the worker.
    static Store* s = new Store;
    struct Guard { Store* st; ~Guard() { st->shutdown(); } };
    static Guard guard { s };
    return *s;
}

void build (Slot& s)
{
    const auto v = s.version.load (std::memory_order_acquire);
    if (v == s.tableVersion) return;
    const int index = s.published.load (std::memory_order_acquire).current;
    if (index < 0) return;
    const auto& take = *s.takes[(size_t) index].load (std::memory_order_acquire);
    const int length = take.buffer.getNumSamples();
    const int frameSize = Wavetable::frameSize;
    std::vector<std::vector<float>> frames;
    for (int start = 0; start + frameSize <= length && (int) frames.size() < 256; start += frameSize)
    {
        std::vector<float> f ((size_t) frameSize);
        for (int i = 0; i < frameSize; ++i)
        {
            float x = 0.0f;
            for (int c = 0; c < take.buffer.getNumChannels(); ++c) x += take.buffer.getSample (c, start + i);
            f[(size_t) i] = x / (float) std::max (1, take.buffer.getNumChannels());
        }
        frames.push_back (std::move (f));
    }
    s.tableVersion = v;
    if (frames.empty()) return;
    auto table = std::make_unique<Wavetable>();
    table->buildFromFrames (frames);
    s.table.store (table.get(), std::memory_order_release);
    s.tables.push_back (std::move (table));
    while (s.tables.size() > 16) s.tables.pop_front();
}

void startWorker()
{
    auto& st = store();
    if (st.running.exchange (true)) return;
    st.worker = std::thread ([&st]
    {
        while (st.running.load())
        {
            {
                const std::lock_guard<std::mutex> hold (st.lock);
                for (auto& s : st.slots) build (s);
            }
            std::this_thread::sleep_for (std::chrono::milliseconds (60));
        }
        st.finished.store (true); // (the last touch of the store)
    });
}
} // namespace

void prepareSlot (int slot, double rate)
{
    if (slot < 0 || slot >= numSlots) return;
    auto& st = store();
    startWorker();
    const std::lock_guard<std::mutex> hold (st.lock);
    auto& s = st.slots[(size_t) slot];
    const int wanted = (int) (rate * maxSeconds) + 1;
    if (s.capacity.load() >= wanted) return;
    // Growing swaps the memory: only before any take plays from it. The old
    // takes are kept (another instance may be recording into one); a recorder
    // still on an old take just fails to publish. The takes go in before the
    // capacity, which beginTake reads first.
    if (s.published.load().current >= 0) return;
    for (auto& t : s.takes)
    {
        auto take = std::make_unique<Take>();
        // (Two recorders at once are rare: the last take's memory is only taken by the system once it is written.)
        const bool spare = &t == &s.takes.back();
        take->buffer.setSize (2, wanted, false, spare, false);
        if (! spare) take->buffer.clear();
        take->name = "Capture " + juce::String (slot + 1);
        t.store (take.get(), std::memory_order_release);
        s.owned.push_back (std::move (take));
    }
    s.capacity.store (wanted, std::memory_order_release);
}

SampleData* beginTake (int slot)
{
    if (slot < 0 || slot >= numSlots) return nullptr;
    auto& s = store().slots[(size_t) slot];
    const int cap = s.capacity.load (std::memory_order_acquire);
    if (cap <= 0) return nullptr;
    for (int i = 0; i < Slot::numTakes; ++i)
    {
        if (s.published.load (std::memory_order_acquire).holds (i)) continue;
        auto* t = s.takes[(size_t) i].load (std::memory_order_acquire);
        if (t == nullptr || t->claimed.exchange (true)) continue;
        // (Another recorder may have published it just before the claim.)
        if (s.published.load().holds (i)) { t->claimed.store (false); continue; }
        t->buffer.setSize (2, cap, false, false, true); // (no allocation: within its memory)
        return t;
    }
    return nullptr;
}

void cancel (SampleData* take)
{
    if (take != nullptr) static_cast<Take*> (take)->claimed.store (false);
}

int capacity (int slot) { return slot < 0 || slot >= numSlots ? 0 : store().slots[(size_t) slot].capacity.load(); }

void publish (int slot, SampleData* take, int length, double rate)
{
    if (take == nullptr) return;
    if (slot < 0 || slot >= numSlots || length <= 0) { cancel (take); return; }
    auto& s = store().slots[(size_t) slot];
    int index = -1;
    for (int i = 0; i < Slot::numTakes; ++i) if (s.takes[(size_t) i].load() == take) index = i;
    if (index < 0) { cancel (take); return; }
    take->buffer.setSize (2, std::min (length, s.capacity.load()), true, false, true);
    take->sampleRate = rate;
    auto was = s.published.load();
    while (! s.published.compare_exchange_weak (was, { (std::int16_t) index, was.current })) {}
    cancel (take); // (published first: nobody claims it in between)
    s.version.fetch_add (1, std::memory_order_acq_rel);
}

const SampleData* current (int slot)
{
    if (slot < 0 || slot >= numSlots) return nullptr;
    auto& s = store().slots[(size_t) slot];
    const int index = s.published.load (std::memory_order_acquire).current;
    return index < 0 ? nullptr : s.takes[(size_t) index].load (std::memory_order_acquire);
}

std::uint32_t version (int slot) { return slot < 0 || slot >= numSlots ? 0 : store().slots[(size_t) slot].version.load(); }

const Wavetable* table (int slot)
{
    return slot < 0 || slot >= numSlots ? nullptr : store().slots[(size_t) slot].table.load (std::memory_order_acquire);
}

int slotFromData (const std::string& data)
{
    if (data.rfind ("capture:", 0) != 0) return -1;
    const int n = std::atoi (data.c_str() + 8);
    return n >= 1 && n <= numSlots ? n - 1 : -1;
}

std::string dataForSlot (int slot) { return "capture:" + std::to_string (slot + 1); }

void buildTableNow (int slot)
{
    if (slot < 0 || slot >= numSlots) return;
    auto& st = store();
    const std::lock_guard<std::mutex> hold (st.lock);
    build (st.slots[(size_t) slot]);
}
} // namespace ilm::Capture
