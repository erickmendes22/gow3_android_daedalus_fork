// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
namespace Ub2DescriptorPayload {
constexpr std::size_t MaxBindings = 64;
// Compact descriptor records use less storage per draw. Publish a partially
// filled compact chunk earlier only when the recorder has no queued work.
constexpr bool ShouldKickCompact(std::size_t bytes, bool compact, std::size_t queued,
                                 bool enabled) noexcept {
    return enabled && compact && queued == 0 &&
           bytes >= 24 * 1024 && bytes < 32 * 1024;
}
struct alignas(8) Slot { std::byte data[24]; };
static_assert(sizeof(Slot)==24 && alignof(Slot)==8);
constexpr bool Matches(std::uint32_t index, std::uint32_t expected_type,
                       std::uint32_t binding, std::uint32_t type,
                       std::uint32_t count, std::uint32_t array_element, bool extended) {
    return binding==index && type==expected_type && count==1 && !array_element && !extended;
}
template<class T> bool Copy(Slot& dst, const T* src) {
    static_assert(std::is_trivially_copyable_v<T> && sizeof(T)==sizeof(Slot));
    if (!src) return false;
    std::memcpy(dst.data,src,sizeof(T));
    return true;
}
}
