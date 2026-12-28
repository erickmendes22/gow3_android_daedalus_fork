#pragma once
#include <cstdint>
#include <atomic>
#include <cstdlib>

namespace Gow118 {
// Advisory pressure only. Reclamation still requires a completed GPU tick.
inline std::atomic<bool> trim{false};
inline bool enabled() {
    static const bool active = std::getenv("GOW109_SURFACES") &&
                               !std::getenv("GOW118_LEGACY_GC");
    return active;
}
constexpr bool tight(bool was, std::uint64_t usage, std::uint64_t pressure) {
    return pressure && usage >= pressure - pressure / (was ? 8 : 16);
}
constexpr std::uint64_t floor_blocks(bool upload, std::uint64_t keep) {
    const auto cap = upload ? 12u : 2u;
    return keep < cap ? keep : cap;
}
}

namespace Gow116 {
// Only count new driver allocations made by this thread inside vmaCreateImage.
// Concurrent allocations from the upload pool must not inflate the measurement.
inline thread_local std::uint64_t allocated_bytes = 0;

// Limit idle churn on mobile when there is headroom. Preserve the existing
// tick policy when close to pressure. This never delays critical collection.
struct Recent {
    // A submission is not a frame. Bound ordinary cleanup in wall time,
    // independently of how many times the renderer flushes its queue.
    unsigned used{};
    std::uint64_t last_slice{};
    std::uint64_t history[65]{};
    std::uint64_t bucket{};

    unsigned quota() const { return used >= 5 ? 0 : 5 - used; }
    void record() { if (used < 5) ++used; }

    // Sample the eight-second retention horizon every 125 ms. The
    // pressure and critical paths still use the original tick limits.
    std::uint64_t smooth(std::uint64_t slice, std::uint64_t tick,
                         std::uint64_t usage, std::uint64_t pressure) {
        if (slice != last_slice) {
            used = 0;
            last_slice = slice;
        }
        const auto now = slice / 8;
        if (now != bucket) {
            const auto gap = now - bucket;
            for (unsigned i = 0; i < 65 && i < gap; ++i)
                history[(now - i) % 65] = tick;
            bucket = now;
        }
        if (usage >= pressure - pressure / 16) return tick;
        return now < 64 ? 0 : history[(now - 64) % 65];
    }

    // R118/R119 fallback for side-by-side tests.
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
        // Shorten the eight-second hold gradually before the pressure threshold.
        const unsigned age = Gow118::enabled() && usage >= pressure-pressure/8 ? 3 : 8;
        auto idle=ticks[(now-age)%9];
        return idle<limit ? idle : limit;
    }
};
}
