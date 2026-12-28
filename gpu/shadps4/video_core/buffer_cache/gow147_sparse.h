#pragma once
#include <cstddef>
#include <cstdint>

namespace Gow147 {
// Sparse backing is retained for the arena lifetime. Never recycle a live byte.
// At most one partially filled slab per cache. Large requests bypass its tail.
template<class Memory> struct Slab {
    using Size = std::uint64_t;
    static constexpr Size capacity = 256 * 1024;
    struct Slice { Memory memory; Size offset; };
    Memory current{};
    Size cursor = capacity;

    template<class Allocate>
    Slice Get(Size bytes, Allocate allocate) {
        if (cursor == capacity && bytes < capacity) {
            if (auto fresh = allocate(capacity, true)) {
                current = fresh;
                cursor = 0;
            }
        }
        if (bytes > capacity - cursor) return {allocate(bytes, false), 0};
        const auto start = cursor;
        cursor += bytes;
        return {current, start};
    }
};

// One arena only. Never sort or join distinct mappings, holes or unbinds.
template<class Binds>
void Compact(Binds& binds) {
    std::size_t n = 0;
    for (auto& b : binds) {
        if (n && b.memory && b.size) {
            auto& a = binds[n-1];
            if (a.size && a.memory == b.memory && a.flags == b.flags &&
                b.resourceOffset > a.resourceOffset && b.resourceOffset - a.resourceOffset == a.size &&
                b.memoryOffset > a.memoryOffset && b.memoryOffset - a.memoryOffset == a.size) {
                a.size += b.size;
                continue;
            }
        }
        if (&b != &binds[n]) binds[n] = b;
        ++n;
    }
    binds.resize(n);
}
} // namespace Gow147
