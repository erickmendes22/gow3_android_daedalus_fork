#pragma once
#include <cstdint>

namespace Gow116 {
// Only count new driver allocations made by this thread inside vmaCreateImage.
// Concurrent allocations from the upload pool must not inflate the measurement.
inline thread_local std::uint64_t allocated_bytes = 0;

// Limit idle churn on mobile when there is headroom. Preserve the existing
// tick policy when close to pressure. This never delays critical collection.
struct Recent {
    std::uint64_t ticks[9]{};
    std::uint64_t previous{};
    std::uint64_t cutoff(std::uint64_t now, std::uint64_t tick, std::uint64_t limit,
                         std::uint64_t usage, std::uint64_t pressure) {
        if (now != previous) {
            for (unsigned i=0; i<9 && i<now-previous; ++i)
                ticks[(now-i)%9]=tick;
            previous=now;
        }
        if (now<8 || usage>=pressure-pressure/16) return limit;
        auto idle=ticks[(now-8)%9];
        return idle<limit ? idle : limit;
    }
};
}
