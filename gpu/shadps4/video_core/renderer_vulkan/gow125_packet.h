// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <cstddef>
#include <cstring>
#include <span>
#include <type_traits>

namespace Gow125 {
// All descriptor payload types in the Android ABI have 8-byte alignment.
// One allocation owns both the writes and their arrays until replay.
template <class Write, class Allocate>
std::span<const Write> Pack(std::span<const Write> input, Allocate allocate) {
    if (input.empty()) return {};
    size_t bytes = input.size_bytes();
    for (const auto& w : input) {
        bytes += size_t(w.descriptorCount) *
                 ((w.pBufferInfo ? sizeof(*w.pBufferInfo) : 0) +
                  (w.pImageInfo ? sizeof(*w.pImageInfo) : 0) +
                  (w.pTexelBufferView ? sizeof(*w.pTexelBufferView) : 0));
    }
    auto* storage = static_cast<std::byte*>(allocate(bytes, alignof(Write)));
    if (!storage) return {};
    static_assert(std::is_trivially_copyable_v<Write> && sizeof(size_t) >= 8);
    auto* writes = static_cast<Write*>(std::memcpy(storage, input.data(), input.size_bytes()));
    auto* cursor = storage + input.size_bytes();
    for (size_t i = 0; i < input.size(); ++i) {
        auto& w = writes[i];
        auto copy = [&]<class T>(const T*& ptr) {
            static_assert(std::is_trivially_copyable_v<T> && alignof(T) <= alignof(Write)
                          && sizeof(T) % alignof(Write) == 0);
            if (!ptr || !w.descriptorCount) return;
            const size_t n = sizeof(T) * w.descriptorCount;
            ptr = static_cast<const T*>(w.descriptorCount == 1 ?
                std::memcpy(cursor, ptr, sizeof(T)) : std::memcpy(cursor, ptr, n));
            cursor += n;
        };
        copy(w.pBufferInfo);
        copy(w.pImageInfo);
        copy(w.pTexelBufferView);
    }
    return {writes, input.size()};
}

template <class Buffer, class Size>
struct Streams {
    const Buffer* buffers;
    const Size* offsets;
    const Size* sizes;
};

template <class Buffer, class Size, class Allocate>
Streams<Buffer, Size> PackStreams(const Buffer* buffers, const Size* offsets,
                                 const Size* sizes, size_t count, Allocate allocate) {
    static_assert(alignof(Buffer) == alignof(Size) && std::is_trivially_copyable_v<Buffer>
                  && std::is_trivially_copyable_v<Size>);
    auto* p = static_cast<std::byte*>(allocate(count * (sizeof(Buffer) + 2 * sizeof(Size)),
                                              alignof(Buffer)));
    if (!p) return {buffers, offsets, sizes}; // Synchronous recording
    const auto b = count * sizeof(Buffer), s = count * sizeof(Size);
    return {static_cast<Buffer*>(std::memcpy(p, buffers, b)),
            static_cast<Size*>(std::memcpy(p + b, offsets, s)),
            static_cast<Size*>(std::memcpy(p + b + s, sizes, s))};
}
} // namespace Gow125
