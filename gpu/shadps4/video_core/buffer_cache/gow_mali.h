// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>

namespace VideoCore::GowMali {
using Word = std::uint64_t;

constexpr bool NeedsBacking(Word vendor, bool binding, bool residency) {
    return vendor == 0x13b5 && !(binding && residency);
}

constexpr bool Robust(bool arm, bool buffer2, bool image2, bool buffer, bool image) {
    return (buffer2 || (arm && buffer)) && (image2 || (arm && image));
}

// A request may enclose entire old allocations, including holes between them.
// Expand both endpoints to keep ownership of every old allocation indivisible.
struct Span { Word begin, end; };
template<class Lookup>
Span Expand(Word first, Word last, Lookup lookup) {
    return {lookup(first).begin, lookup(last).end};
}

template<class Lookup, class Visit>
bool Walk(Word begin, Word end, Lookup lookup, Visit visit) {
    while (begin < end) {
        const auto owner = lookup(begin);
        if (begin < owner.begin || owner.end <= begin) return false;
        const Word next = std::min(end, owner.end);
        visit(begin, next);
        begin = next;
    }
    return true;
}
} // namespace VideoCore::GowMali
