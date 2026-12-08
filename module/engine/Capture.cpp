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
struct Slot
{
    std::array<std::unique_ptr<SampleData>, 3> takes;
    std::atomic<int> capacity { 0 };
    std::atomic<int> currentIndex { -1 }, previousIndex { -1 };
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
    std::atomic<bool> running { false };
    ~Store()
    {
        running = false;
        if (worker.joinable()) worker.join();
    }
};

Store& store()
{
    static Store s;
    return s;
}

void build (Slot& s)
{
    const auto v = s.version.load (std::memory_order_acquire);
    if (v == s.tableVersion) return;
    const int index = s.currentIndex.load (std::memory_order_acquire);
    if (index < 0) return;
    const auto& take = *s.takes[(size_t) index];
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
    // Growing replaces the memory: only before any take plays from it.
    if (s.currentIndex.load() >= 0) return;
    for (auto& t : s.takes)
    {
        t = std::make_unique<SampleData>();
        t->buffer.setSize (2, wanted);
        t->buffer.clear();
        t->name = "Capture " + juce::String (slot + 1);
    }
    s.capacity = wanted;
}

SampleData* beginTake (int slot)
{
    if (slot < 0 || slot >= numSlots) return nullptr;
    auto& s = store().slots[(size_t) slot];
    if (s.capacity.load (std::memory_order_acquire) <= 0) return nullptr;
    const int cur = s.currentIndex.load(), prev = s.previousIndex.load();
    for (int i = 0; i < 3; ++i)
        if (i != cur && i != prev)
        {
            auto* t = s.takes[(size_t) i].get();
            t->buffer.setSize (2, s.capacity.load(), false, false, true); // (no allocation: within its memory)
            return t;
        }
    return nullptr;
}

int capacity (int slot) { return slot < 0 || slot >= numSlots ? 0 : store().slots[(size_t) slot].capacity.load(); }

void publish (int slot, SampleData* take, int length, double rate)
{
    if (slot < 0 || slot >= numSlots || take == nullptr || length <= 0) return;
    auto& s = store().slots[(size_t) slot];
    int index = -1;
    for (int i = 0; i < 3; ++i) if (s.takes[(size_t) i].get() == take) index = i;
    if (index < 0) return;
    take->buffer.setSize (2, std::min (length, s.capacity.load()), true, false, true);
    take->sampleRate = rate;
    s.previousIndex.store (s.currentIndex.load());
    s.currentIndex.store (index, std::memory_order_release);
    s.version.fetch_add (1, std::memory_order_acq_rel);
}

const SampleData* current (int slot)
{
    if (slot < 0 || slot >= numSlots) return nullptr;
    auto& s = store().slots[(size_t) slot];
    const int index = s.currentIndex.load (std::memory_order_acquire);
    return index < 0 ? nullptr : s.takes[(size_t) index].get();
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
