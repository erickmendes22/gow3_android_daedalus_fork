// Synthetic PushRange61 cache microbenchmark using rounded workload proportions.
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

struct Delta { std::size_t offset{}, size{}; };
using Data = std::array<unsigned char, 128>;
static volatile std::uint64_t sink = 0;

struct Cache {
    std::size_t size = 128;
    unsigned layout = 1;
    Data bytes{};
#if defined(__GNUC__)
    __attribute__((noinline))
#endif
    Delta update(const Data& src, bool range_copy) {
        std::size_t first = 0, last = src.size();
        const auto* p = src.data();
        if (size == src.size() && layout == 1) {
            while (first < src.size() && std::memcmp(p + first, bytes.data() + first, 4) == 0)
                first += 4;
            while (last > first && std::memcmp(p + last - 4, bytes.data() + last - 4, 4) == 0)
                last -= 4;
        }
        if (range_copy) {
            if (first == last) return {0, 0};
            std::memcpy(bytes.data() + first, p + first, last - first);
        } else {
            std::memcpy(bytes.data(), p, src.size());
        }
        size = src.size();
        layout = 1;
        return {first, last - first};
    }
};

constexpr std::uint64_t kCalls = 12'000'000;
constexpr std::uint64_t kPartial = 5'322'000;
constexpr std::uint64_t kUnchanged = 2'050'000;

#if defined(__GNUC__)
__attribute__((noinline))
#endif
double Run(bool range_copy) {
    Cache cache;
    Data src{};
    std::uint64_t checksum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t i = 0; i < kCalls; ++i) {
        if (i >= kUnchanged && i < kUnchanged + kPartial) {
            const std::uint64_t part = i - kUnchanged;
            const std::size_t span = (part < 21) ? 60 : 64;
            const auto value = static_cast<unsigned char>((part * 17 + 1) & 0xff);
            std::fill(src.begin() + 32, src.begin() + 32 + span, value);
        } else if (i >= kUnchanged + kPartial) {
            const auto value = static_cast<unsigned char>((i * 3 + 91) & 0xff);
            for (std::size_t j = 0; j < src.size(); ++j)
                src[j] = static_cast<unsigned char>(value + j);
        }
        const Delta d = cache.update(src, range_copy);
        checksum += d.offset + d.size + cache.bytes[(i * 13) & 127];
    }
    sink = sink + checksum;
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

int main() {
    Cache c;
    Data src{};
    src.fill(0x42);
    const Delta first = c.update(src, true);
    if (first.offset != 0 || first.size != 128) return 2;
    const Delta identical = c.update(src, true);
    if (identical.size != 0) return 3;
    src[36] = 0x43;
    const Delta partial = c.update(src, true);
    if (partial.offset != 36 || partial.size != 4 || c.bytes != src) return 4;

    std::array<double, 5> full{}, optimized{};
    for (unsigned i = 0; i < full.size(); ++i) {
        full[i] = Run(false);
        optimized[i] = Run(true);
    }
    std::sort(full.begin(), full.end());
    std::sort(optimized.begin(), optimized.end());
    const double saved = full[2] - optimized[2];
    std::printf("PushRange61 synthetic calls=%llu full_copy=%.3fms range_copy=%.3fms saved=%.3fms\n",
        static_cast<unsigned long long>(kCalls), full[2], optimized[2], saved);
    return saved >= 1.0 ? 0 : 1;
}
