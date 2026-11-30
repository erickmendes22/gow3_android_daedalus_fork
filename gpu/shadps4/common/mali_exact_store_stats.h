// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include "common/mali_disjoint_policy.h"
namespace Common::MaliStoreStats {
enum class Gate : unsigned { Attempt, Disabled, GpuThread, Text, Opcode, Decoded,
    Busy, NoTiny, Conflict, Unwatched, InvalidRange, Unmapped, GpuDirty,
    ImageOverlap, Backing, Success, Count };
static_assert(std::atomic<std::uint64_t>::is_always_lock_free);
inline std::array<std::atomic<std::uint64_t>, unsigned(Gate::Count)> counts{};
inline std::atomic<std::uint64_t> rejected_pc{}, rejected_opcode{}, rejected_address{};
inline void Hit(Gate g) { counts[unsigned(g)].fetch_add(1,std::memory_order_relaxed); }
inline bool Reject(Gate g) { Hit(g); return false; }
inline void RejectInstruction(Gate g,std::uint64_t pc,std::uint64_t opcode,std::uint64_t addr) {
    rejected_pc.store(pc,std::memory_order_relaxed);
    rejected_opcode.store(opcode,std::memory_order_relaxed);
    rejected_address.store(addr,std::memory_order_relaxed);
    Hit(g);
}
inline bool Allowed(MaliDisjointPolicy::Decision d) {
    using D=MaliDisjointPolicy::Decision;
    switch(d) {
        case D::Allow:return true;
        case D::NoTiny:return Reject(Gate::NoTiny);
        case D::Conflict:return Reject(Gate::Conflict);
        case D::Unwatched:return Reject(Gate::Unwatched);
        case D::InvalidRange:return Reject(Gate::InvalidRange);
    }
    return false;
}
inline void Report() {
    static constexpr std::array names={"attempt","disabled","gpu_thread","text","opcode","decoded",
        "busy","no_tiny","conflict","unwatched","range","unmapped","gpu_dirty","image_overlap","backing","success"};
    static_assert(names.size()==counts.size());
    std::array<std::uint64_t,names.size()> snapshot{};
    bool any=false;
    for(unsigned i=0;i<snapshot.size();++i) {
        snapshot[i]=counts[i].exchange(0,std::memory_order_relaxed);
        any|=snapshot[i]!=0;
    }
    if(!any)return;
    std::printf("GOW3_MALI_EXACT_STORE");
    for(unsigned i=0;i<snapshot.size();++i)
        std::printf(" %s=%llu",names[i],(unsigned long long)snapshot[i]);
    std::printf(" last_reject_pc=%llx opcode=%08llx addr=%llx\n",
        (unsigned long long)rejected_pc.load(std::memory_order_relaxed),
        (unsigned long long)rejected_opcode.load(std::memory_order_relaxed),
        (unsigned long long)rejected_address.load(std::memory_order_relaxed));
}
}
