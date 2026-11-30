// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <optional>

namespace Common::Arm64DisjointStore {
struct Store { std::uint64_t size, value, high = 0; };

inline bool ValidRange(std::uint64_t addr, std::uint64_t size, std::uint64_t fault) {
    return addr == fault && !(addr & (size - 1)) &&
           (addr & 4095u) + size <= 4096 && addr <= UINT64_MAX - size;
}

template<class Regs>
inline std::optional<std::uint64_t> RegisterOffset(std::uint32_t ins, const Regs& regs,
                                                   unsigned shift) {
    const unsigned rm = (ins >> 16) & 31, option = (ins >> 13) & 7;
    std::uint64_t offset = rm == 31 ? 0 : std::uint64_t(regs[rm]);
    switch (option) {
    case 2: offset = std::uint32_t(offset); break; // UXTW
    case 3: break; // LSL
    case 6: offset = std::uint64_t(std::int64_t(std::int32_t(offset))); break; // SXTW
    case 7: break; // SXTX (two's complement)
    default: return {};
    }
    return offset << (((ins >> 12) & 1) ? shift : 0);
}

// Only naturally aligned ordinary STR/STUR; no writeback, pairs, release,
// exclusive or atomic stores. Compare the real effective address with si_addr.
template<class Regs>
inline std::optional<Store> Decode(std::uint32_t instruction, const Regs& regs,
                                   std::uint64_t sp, std::uint64_t fault) {
    const unsigned rn = (instruction >> 5) & 31, rt = instruction & 31;
    const unsigned shift = instruction >> 30;
    const std::uint64_t size = std::uint64_t{1} << shift;
    const std::uint64_t base = rn == 31 ? sp : regs[rn];
    std::uint64_t addr{};
    if ((instruction & 0x3fc00000u) == 0x39000000u) {
        addr = base + ((instruction >> 10) & 4095u) * size;
    } else if ((instruction & 0x3fe00c00u) == 0x38000000u) {
        const auto imm = static_cast<std::int64_t>((instruction >> 12) & 511u);
        addr = base + (imm >= 256 ? imm - 512 : imm);
    } else if ((instruction & 0x3fe00c00u) == 0x38200800u) {
        const auto off = RegisterOffset(instruction, regs, shift);
        if (!off) return {};
        addr = base + *off;
    } else return {};
    if (!ValidRange(addr, size, fault)) return {};
    return Store{size, rt == 31 ? 0 : std::uint64_t(regs[rt])};
}

// SIMD STR B/H/S/D/Q. V-register data is supplied only from a validated
// Linux FPSIMD signal frame. The 128-bit path executes an actual STR Q.
template<class Regs>
inline std::optional<Store> DecodeVector(std::uint32_t ins, const Regs& regs,
                                        std::uint64_t sp, std::uint64_t fault,
                                        std::uint64_t low, std::uint64_t high) {
    const bool quad = (ins & 0xc0c00000u) == 0x00800000u;
    const unsigned shift = quad ? 4 : (ins >> 30);
    const auto size = std::uint64_t{1} << shift;
    const unsigned rn = (ins >> 5) & 31;
    const std::uint64_t base = rn == 31 ? sp : regs[rn];
    const std::uint32_t form = ins & 0x3fc00000u;
    std::uint64_t addr{};
    if (form == (quad ? 0x3d800000u : 0x3d000000u)) {
        addr = base + ((ins >> 10) & 4095u) * size;
    } else if ((ins & 0x3fe00c00u) == (quad ? 0x3c800000u : 0x3c000000u)) {
        const auto imm = static_cast<std::int64_t>((ins >> 12) & 511u);
        addr = base + (imm >= 256 ? imm - 512 : imm);
    } else if ((ins & 0x3fe00c00u) == (quad ? 0x3ca00800u : 0x3c200800u)) {
        const auto off = RegisterOffset(ins, regs, shift);
        if (!off) return {};
        addr = base + *off;
    } else return {};
    if (!ValidRange(addr, size, fault)) return {};
    return Store{size, low, high};
}
}
