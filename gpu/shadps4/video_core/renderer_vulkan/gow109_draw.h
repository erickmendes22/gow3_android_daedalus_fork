// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstring>
#include <cstdint>

namespace Gow109 {
// Both views remain immutable until the packet is retired. The flat view
// often begins with an exact copy of the raw user data.
inline uint32_t FlatOffset(const void* user, uint32_t words, const void* flat, uint32_t count) {
    return words && count >= words && !std::memcmp(user,flat,words*sizeof(uint32_t)) ? 0 : words;
}
struct Range { uint32_t first, count; };
template<class Streams>
inline Range UpdateStreams(Streams& prev,const Streams& cur,bool valid) {
    const uint32_t n = cur.num_buffers;
    if (!valid || n != prev.num_buffers) {
        prev.host_buffers=cur.host_buffers;
        prev.host_offsets=cur.host_offsets;
        prev.host_sizes=cur.host_sizes;
        prev.num_buffers=n;
        return {0,n};
    }
    auto equal = [&](uint32_t i) {
        return prev.host_offsets[i]==cur.host_offsets[i] && prev.host_buffers[i]==cur.host_buffers[i] &&
               prev.host_sizes[i]==cur.host_sizes[i];
    };
    uint32_t first=0, end=n;
    while (first<end && equal(first)) ++first;
    while (first<end && equal(end-1)) --end;
    for (auto i=first;i<end;++i) {
        prev.host_buffers[i]=cur.host_buffers[i];
        prev.host_offsets[i]=cur.host_offsets[i];
        prev.host_sizes[i]=cur.host_sizes[i];
    }
    return {first,end-first};
}
}
