// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "session_stop.h"
#include "fiber_registers.h"

namespace GowSession {
// Only architectural fields go back to FEX. Do not write a saved pointer
// to a JIT cache, return trampoline, signal handler or private GDT.
template<class State>
struct CpuWorker {
    Worker slot;
    uint64_t invocation{};
    unsigned locks{};
    void mutex(int delta) {
        if(delta>0) ++locks;
        else if(locks) --locks;
    }
    uintptr_t low{},high{};
    State shadow{};
    void stack(void *top,size_t bytes) {
        high=reinterpret_cast<uintptr_t>(top);
        low=bytes && bytes<=high ? high-bytes : high;
    }
    template<class Reset>
    void park(Stop& gate,State& live,uintptr_t sp,unsigned depth,Reset reset) {
        if (!gate.requested()) return;
        if (locks || depth!=1 || sp<low || sp>=high) {
            slot.reason.store(locks?1:depth!=1?2:3,std::memory_order_relaxed);
            return;
        }
        RestoreFiberRegisters(shadow,live);
        if (gate.boundary(slot,{&shadow,reinterpret_cast<void*>(low),sizeof(shadow),
                                high-low,invocation})) {
            RestoreFiberRegisters(live,shadow);
            reset();
        }
    }
};
}
