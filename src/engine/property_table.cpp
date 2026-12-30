// LeakD Env Logger - by Prostone - leakd.fr
#include "engine/instance.h"

#include <atomic>

namespace rbx {
namespace {
std::atomic<uint64_t> changes{1};
}

uint64_t PropertyTable::assemblies() { return changes.load(std::memory_order_relaxed); }
void PropertyTable::assemblyChanged() { changes.fetch_add(1, std::memory_order_relaxed); }

}
