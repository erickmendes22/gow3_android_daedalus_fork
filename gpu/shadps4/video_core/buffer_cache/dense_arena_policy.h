// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <algorithm>
namespace DenseArenaPolicy {
using u64 = std::uint64_t;
struct Span { u64 begin{}, end{}; };
constexpr unsigned PageBits(bool dense, u64 max_buffer, u64 sparse_mib, u64 dense_mib) {
    const u64 desired = dense ? (dense_mib == 16 || dense_mib == 32 || dense_mib == 64 ? dense_mib : 64) :
        (sparse_mib == 512 || sparse_mib == 1024 || sparse_mib == 2048 ? sparse_mib : 4096);
    const unsigned minimum = dense ? 24 : (desired == 512 ? 29 : 30);
    unsigned bits = 32;
    while (bits > minimum && ((u64{1} << bits) > (desired << 20) ||
                              (u64{2} << bits) > max_buffer)) --bits;
    return bits;
}
// Full transitive union of all arenas intersecting the requested span.
template<class Lookup>
constexpr Span Expand(u64 begin, u64 end, u64 page_count, Lookup lookup) {
    if (begin >= end || end > page_count) return {};
    bool changed;
    do {
        changed = false;
        for (u64 page = begin; page < end; ++page) {
            const Span old = lookup(page);
            if (!old.end) continue;
            if (old.begin > page || old.end <= page || old.end > page_count) return {};
            if (old.begin < begin) { begin = old.begin; changed = true; }
            if (old.end > end) { end = old.end; changed = true; }
        }
    } while (changed);
    return {begin,end};
}
}
