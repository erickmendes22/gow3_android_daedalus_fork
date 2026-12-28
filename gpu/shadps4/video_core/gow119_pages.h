// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>
namespace Gow119 {
// Caller holds all page locks. Only a uniform transition between zero
// watchers and a single write watcher can be performed in bulk.
template<bool track, class State>
bool uniform(State* states, std::size_t count) {
    static_assert(sizeof(State) == 2 && std::is_trivially_copyable_v<State>);
    if (count < 16) return false;
    constexpr State before{track ? 0 : 1, 0};
    constexpr State after{track ? 1 : 0, 0};
    constexpr auto group = [] {
        std::array<State, 16> a{};
        a.fill(State{track ? 0 : 1, 0});
        return a;
    }();
    std::size_t i = 0;
    for (; i + group.size() <= count; i += group.size()) {
        if (std::memcmp(states + i, group.data(), sizeof(group)) != 0) return false;
    }
    for (; i < count; ++i) {
        if (std::memcmp(states + i, &before, sizeof(before)) != 0) return false;
    }
    std::fill_n(states, count, after);
    return true;
}
}
