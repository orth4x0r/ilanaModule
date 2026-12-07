#include "Tables.h"

#include "dsp/TableFactory.h"
#include "dsp/Wavetable.h"

#include <algorithm>
#include <atomic>
#include <memory>
#include <mutex>

namespace ilm::Tables
{
namespace
{
struct Store
{
    std::vector<std::atomic<Wavetable*>> slots;
    std::mutex buildLock;
    Store() : slots ((size_t) TableFactory::getNumFactoryTables()) {}
    // Tables live as long as the process: a box may still hold one while a
    // plan retires, so they are never freed.
};

Store& store()
{
    static Store s;
    return s;
}
} // namespace

int count() { return (int) store().slots.size(); }

std::vector<std::string> names()
{
    std::vector<std::string> out;
    for (auto& n : TableFactory::getFactoryTableNames()) out.push_back (n.toStdString());
    return out;
}

void warm (int index)
{
    auto& s = store();
    if (index < 0 || index >= (int) s.slots.size()) return;
    if (s.slots[(size_t) index].load (std::memory_order_acquire) != nullptr) return;
    const std::lock_guard<std::mutex> lock (s.buildLock);
    if (s.slots[(size_t) index].load (std::memory_order_acquire) != nullptr) return;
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
} // namespace ilm::Tables
