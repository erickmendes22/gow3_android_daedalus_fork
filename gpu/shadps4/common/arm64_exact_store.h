// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <cstdint>
#include <optional>

namespace Common::Arm64ExactStore {
struct Store {
    std::uint64_t address{}, lane{}, next_base{};
    alignas(16) std::array<std::uint64_t, 4> data{};
    unsigned count{}, base{};
    bool vector{}, writeback{};
    std::uint64_t Size() const { return lane * count; }
};
inline std::uint64_t SignedOffset(unsigned value, unsigned bits) {
    const auto sign = 1u << (bits - 1);
    return value & sign ? std::uint64_t(value) - (1ull << bits) : value;
}
// Recognize only ordinary stores. No exclusive, atomic, release, unprivileged,
// non-temporal or constrained-unpredictable writeback instruction is emulated.
// All writes stay within one protected page; reproduce the real access width.
template<class Regs, class ReadVector>
std::optional<Store> Decode(std::uint32_t ins, const Regs& regs, std::uint64_t sp,
                            std::uint64_t fault, ReadVector&& read_vector) {
    Store s{};
    s.base = (ins >> 5) & 31;
    const unsigned rt = ins & 31, rt2 = (ins >> 10) & 31;
    const unsigned opc = ins >> 30;
    s.vector = (ins & 0x04000000u) != 0;
    const auto base = s.base == 31 ? sp : std::uint64_t(regs[s.base]);
    if (s.base == 31 && (sp & 15)) return {};
    s.count = 1;
    s.address = base;
    std::uint64_t offset{};
    unsigned mode{}; // 0: no writeback, 1: post-index, 3: pre-index
    if ((ins & 0x3a400000u) == 0x28000000u) {
        const unsigned pair_mode = (ins >> 23) & 3;
        if (!pair_mode || opc == 3 || (!s.vector && opc == 1)) return {};
        s.count = 2;
        s.lane = s.vector ? (4ull << opc) : (opc == 2 ? 8 : 4);
        offset = SignedOffset((ins >> 15) & 127, 7) * s.lane;
        mode = pair_mode == 2 ? 0 : pair_mode;
    } else {
        const bool quad = s.vector && (ins & 0x00800000u);
        if (quad && opc) return {};
        const unsigned shift = quad ? 4 : opc;
        s.lane = 1ull << shift;
        const std::uint32_t immform = s.vector ? (quad ? 0x3d800000u : 0x3d000000u) : 0x39000000u;
        const std::uint32_t unscaled = s.vector ? (quad ? 0x3c800000u : 0x3c000000u) : 0x38000000u;
        if ((ins & 0x3fc00000u) == immform) {
            offset = ((ins >> 10) & 4095u) * s.lane;
        } else if ((ins & 0x3fe00000u) == unscaled) {
            mode = (ins >> 10) & 3;
            if (mode == 2) return {}; // unprivileged store
            offset = SignedOffset((ins >> 12) & 511u, 9);
        } else if ((ins & 0x3fe00c00u) == (unscaled | 0x00200800u)) {
            const unsigned rm = (ins >> 16) & 31, option = (ins >> 13) & 7;
            offset = rm == 31 ? 0 : std::uint64_t(regs[rm]);
            switch (option) {
            case 2: offset = std::uint32_t(offset); break;
            case 3: break;
            case 6: offset = std::uint64_t(std::int64_t(std::int32_t(offset))); break;
            case 7: break;
            default: return {};
            }
            offset <<= ((ins >> 12) & 1) ? shift : 0;
        } else return {};
    }
    s.writeback = mode != 0;
    if (s.writeback && !s.vector && s.base != 31 &&
        (s.base == rt || (s.count == 2 && s.base == rt2))) return {};
    s.next_base = base + offset;
    if (mode != 1) s.address = s.next_base;
    const auto size = s.Size();
    if (!size || s.address > UINT64_MAX - size || (s.address & (s.lane - 1)) ||
        (s.address & 4095u) + size > 4096 || fault < s.address || fault >= s.address + size) return {};
    if (s.vector) {
        if (!read_vector(rt, s.data.data())) return {};
        if (s.count == 2 && !read_vector(rt2, s.data.data() + 2)) return {};
    } else {
        s.data[0] = rt == 31 ? 0 : std::uint64_t(regs[rt]);
        if (s.count == 2) s.data[2] = rt2 == 31 ? 0 : std::uint64_t(regs[rt2]);
    }
    return s;
}
} // namespace Common::Arm64ExactStore
