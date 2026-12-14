// The factory wavetables shared by every instance (ProcessorInternal.h).
// Moved out of PluginProcessor.cpp when they began building in the background
// (the 10x hunt, 2026-12-14).
#include "ProcessorInternal.h"

#include <chrono>

// Built once per process (the 120 tables take ~0.6 s on four cores, a few
// seconds on one): table 0 now, the rest by a background crew (2026-12-14).
FactoryTables::FactoryTables()
{
    total = TableFactory::getNumFactoryTables();
    owned.resize ((size_t) total);
    tables.reset (new std::atomic<const Wavetable*>[(size_t) total]);
    states.reset (new std::atomic<int>[(size_t) total]);
    for (int i = 0; i < total; ++i)
    {
        tables[(size_t) i].store (nullptr);
        states[(size_t) i].store (0);
    }
    build (0);

    crew = std::thread ([this]
    {
        std::atomic<int> next { 1 };
        const auto work = [this, &next]
        {
            for (auto i = next++; i < total && ! cancel.load(); i = next++)
                build (i);
        };
        // (leave the host some of the machine: it is loading too)
        const auto helpers = juce::jlimit (0, 6, (int) std::thread::hardware_concurrency() - 2);
        std::vector<std::thread> threads;
        for (int t = 0; t < helpers; ++t)
            threads.emplace_back (work);
        work();
        for (auto& thread : threads)
            thread.join();
        finished.store (true, std::memory_order_release);
    });
}

FactoryTables::~FactoryTables()
{
    cancel.store (true);
    if (crew.joinable())
    {
       #if JUCE_WINDOWS
        // (at a DLL's unload the loader lock is held: joining would wait on a
        // thread that can't exit; let the crew finish its table, then go)
        for (int i = 0; i < 2000 && ! finished.load(); ++i)
            std::this_thread::sleep_for (std::chrono::milliseconds (1));
        crew.detach();
       #else
        crew.join();
       #endif
    }
}

const Wavetable* FactoryTables::ready (int index) const
{
    return juce::isPositiveAndBelow (index, total) ? tables[(size_t) index].load (std::memory_order_acquire) : nullptr;
}

const Wavetable* FactoryTables::build (int index)
{
    index = juce::jlimit (0, total - 1, index);
    if (const auto* built = ready (index))
        return built;

    auto expected = 0;
    if (states[(size_t) index].compare_exchange_strong (expected, 1))
    {
        auto table = std::make_unique<Wavetable>();
        table->setName (TableFactory::getFactoryTableNames()[index]);
        table->buildFromFrames (TableFactory::generate (index));
        const auto* raw = table.get();
        owned[(size_t) index] = std::move (table);
        tables[(size_t) index].store (raw, std::memory_order_release);
        states[(size_t) index].store (2, std::memory_order_release);
        return raw;
    }

    while (states[(size_t) index].load (std::memory_order_acquire) != 2) // another thread is building it
        std::this_thread::yield();
    return ready (index);
}

const Wavetable* FactoryTables::tableOrStandIn (int index, bool offline)
{
    if (const auto* built = ready (index))
        return built;
    if (offline || juce::MessageManager::existsAndIsCurrentThread())
        return build (index);
    return ready (0);
}

FactoryTables& FactoryTables::get()
{
    static FactoryTables instance;
    return instance;
}
