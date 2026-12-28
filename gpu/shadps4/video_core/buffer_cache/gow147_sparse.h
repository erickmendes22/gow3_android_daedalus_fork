#pragma once
#include <cstddef>
#include <cstdint>

namespace Gow147 {
// Sparse backing is retained for the arena lifetime. Never recycle a live byte.
// Keep the small mixed slab. Recurring streaming sizes also get a bounded
// four-slot allocation to avoid stranding every large request behind a tail.
template<class Memory> struct Slab {
    using Size = std::uint64_t;
    static constexpr Size capacity = 256 * 1024;
    struct Slice { Memory memory; Size offset; };
    struct Stream {
        Memory memory{};
        unsigned used=4;
    };
    Stream streams[3]{};
    Memory current{};
    Size cursor = capacity;

    template<class Allocate>
    Slice Get(Size bytes, Allocate allocate) {
        if (cursor == capacity && bytes < capacity) {
            if (auto fresh = allocate(capacity, true)) {
                current = fresh;
                cursor = 0;
            } else {
                return {allocate(bytes, false), 0};
            }
        }
        if (bytes > capacity - cursor) {
            const int slot=bytes==96*1024 ? 0 : bytes==176*1024 ? 1 : bytes==256*1024 ? 2 : -1;
            if (slot>=0) {
                auto& stream=streams[slot];
                if (stream.used==4) {
                    if (auto fresh=allocate(bytes*4,true)) {
                        stream.memory=fresh;
                        stream.used=0;
                    }
                }
                if (stream.used<4) return {stream.memory, bytes*stream.used++};
            }
            return {allocate(bytes, false), 0};
        }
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
