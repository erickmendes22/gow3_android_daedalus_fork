// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <atomic>
#include <cstdint>
#include <vector>
#include "gow3_copy.h"
#include "gow3_toggles.h"

extern "C" {
std::uint64_t runtime_disabled_optimizations = 0;
}
namespace Common {
void SetCurrentThreadName(const char*) {}
}

static void Write(const Gow3Copy::Item& item) {
    auto& dest = *reinterpret_cast<std::atomic<unsigned>*>(item.destination);
    dest.fetch_add(1, std::memory_order_relaxed);
}
int main() {
    constexpr unsigned N = 1024;
    constexpr unsigned Epochs = 160;
    std::vector<std::atomic<unsigned>> data(N * Epochs);
    std::atomic<unsigned> seen{0};
    for (unsigned e = 0; e < Epochs; ++e) {
        for (unsigned i = 0; i < N; ++i) {
            Gow3Copy::QueueCopy({Write, nullptr, 0,
                reinterpret_cast<unsigned long long>(&data[e*N+i]), 4096, 0});
        }
        // Mix the pre-existing function tasks into the same epochs.
        Gow3Copy::Async([] {});
        Gow3Copy::AfterCopies([&, e] {
            for (unsigned i = 0; i < N; ++i)
                assert(data[e*N+i].load(std::memory_order_relaxed) == 1);
            assert(seen.fetch_add(1, std::memory_order_relaxed) == e);
        });
        if (e % 4 == 0) Gow3Copy::WaitAsync();
    }
    Gow3Copy::WaitAsync();
    assert(seen == Epochs);
    assert(Gow3Stats::ub2_copy_reused > 0);
    assert(Gow3Stats::ub2_copy_reused + Gow3Stats::ub2_copy_new ==
           Gow3Stats::ub2_copy_batches);
    // Inline remainder and live disable must retain exact contents.
    std::atomic<unsigned> tail{0};
    Gow3Copy::QueueCopy({Write, nullptr, 0,
        reinterpret_cast<unsigned long long>(&tail), 4, 0});
    Gow3Copy::WaitAsync();
    assert(tail == 1);
    runtime_disabled_optimizations = Gow3Toggle::ParallelCopies;
    Gow3Copy::QueueCopy({Write, nullptr, 0,
        reinterpret_cast<unsigned long long>(&tail), 4, 0});
    Gow3Copy::WaitAsync();
    assert(tail == 2);
}
