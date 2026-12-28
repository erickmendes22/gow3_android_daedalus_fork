// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace Gow119 {
// BufferCache only adds physical backings during its lifetime. Remapping
// guest data invalidates dirty bits, not residency. Never cache a Buffer*:
// GetArena can replace it. This table is owned by the command thread.
class Resident {
    using U = std::uint64_t;
    struct Entry { U key{}, bits{}; };
    std::array<Entry, 4096> entries{};
    static constexpr U mask(U lo, U hi) {
        return (~U{} << (lo & 63)) & (~U{} >> (63 - (hi & 63)));
    }
public:
    bool covers(U lo, U hi) const {
        if ((lo >> 6) != (hi >> 6) || hi < lo) return false;
        const auto& e = entries[(lo >> 6) % entries.size()];
        const auto requested = mask(lo, hi);
        return e.key == (lo >> 6) && (e.bits & requested) == requested;
    }
    void remember(U lo, U hi) {
        if ((lo >> 6) != (hi >> 6) || hi < lo) return;
        const U key = lo >> 6;
        auto& e = entries[key % entries.size()];
        if (e.key != key) e = {key, 0};
        e.bits |= mask(lo, hi);
    }
};
}
