// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <optional>

namespace Common::Arm64DisjointStore {
struct Store { std::uint64_t size, value; };
// Only naturally aligned scalar STR (unsigned immediate) and STUR
// (unscaled immediate), no writeback, SIMD, pair, exclusive or atomic stores.
// Verify the computed effective address equals the fault, not an estimate.
template<class Regs>
inline std::optional<Store> Decode(std::uint32_t instruction, const Regs& regs,
                                   std::uint64_t sp, std::uint64_t fault) {
    const unsigned rn = (instruction >> 5) & 31, rt = instruction & 31;
    const std::uint64_t size = std::uint64_t{1} << (instruction >> 30);
    const std::uint64_t base = rn == 31 ? sp : regs[rn];
    std::uint64_t addr{};
    if ((instruction & 0x3fc00000u) == 0x39000000u) {
        addr = base + ((instruction >> 10) & 4095u) * size;
    } else if ((instruction & 0x3fe00c00u) == 0x38000000u) {
        const auto imm = static_cast<std::int64_t>((instruction >> 12) & 511u);
        addr = base + (imm >= 256 ? imm - 512 : imm);
    } else return {};
    if (addr != fault || (addr & (size-1)) || (addr & 4095u) + size > 4096 ||
        addr > UINT64_MAX - size) return {};
    return Store{size, rt == 31 ? 0 : std::uint64_t(regs[rt])};
}
}
