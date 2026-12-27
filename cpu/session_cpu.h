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
    uintptr_t low{},high{};
    State shadow{};
    void stack(void *top,size_t bytes) {
        high=reinterpret_cast<uintptr_t>(top);
        low=bytes && bytes<=high ? high-bytes : high;
    }
    template<class Reset>
    void park(Stop& gate,State& live,uintptr_t sp,unsigned depth,Reset reset) {
        if (!gate.requested() || depth!=1 || sp<low || sp>=high) return;
        RestoreFiberRegisters(shadow,live);
        if (gate.boundary(slot,{&shadow,reinterpret_cast<void*>(low),sizeof(shadow),
                                high-low,invocation})) {
            RestoreFiberRegisters(live,shadow);
            reset();
        }
    }
};
}
