// SPDX-License-Identifier: GPL-2.0-or-later
#include "../cpu/session_cpu.h"
#include <cassert>
#include <thread>
#include <cstdio>
using namespace std::chrono_literals;

// Exercise the same architectural-field copier used in the FEX wrapper.
// This stand-in is not an ARM64 JIT or a device test.
struct State {
    uint64_t rip,gregs[16],pf_raw,af_raw,avx_high[16],xmm[32],flags[32],mm[16],mxcsr,FCW,AbridgedFTW;
    uint64_t host_cookie;
};
int main(){
    GowSession::Stop gate;
    GowSession::CpuWorker<State> cpu{};
    unsigned char stack[2048]{};
    cpu.stack(stack+sizeof(stack),sizeof(stack));
    State live{};
    std::atomic<bool> done{false};
    std::atomic<unsigned> command{0},ack{0},resets{0};
    gate.join(cpu.slot);
    std::thread t([&]{
        while(!done) {
            unsigned n=command.load();
            if(n!=ack.load()){
                if(n==4) ++cpu.invocation;
                live.rip=5+n; live.gregs[13]=n+3; live.host_cookie=n;
                live.avx_high[7]=n*11; live.mm[1]=85+n; live.xmm[3]=n*7; stack[120]=n;
                ack=n;
            }
            if(gate.requested())
                cpu.park(gate,live,reinterpret_cast<uintptr_t>(stack+128),n==3?2:1,[&]{++resets;});
            else std::this_thread::yield();
        }
    });
    auto run=[&](unsigned n){command=n;while(ack.load()!=n) std::this_thread::yield();};
    auto op=[&](bool load) {
        return gate.transact(load,65536,100ms,[](bool) noexcept {return 0;});
    };
    run(1); assert(!op(false));
    run(2); assert(!op(true));
    while(!resets.load()) std::this_thread::yield();
    assert(live.rip==6 && live.gregs[13]==4 && live.host_cookie==2);
    assert(live.avx_high[7]==11 && live.mm[1]==86 && live.xmm[3]==7 && stack[120]==1);
    run(3); assert(op(true)==ETIMEDOUT && stack[120]==3);
    run(4); assert(op(true)==ESTALE && stack[120]==4);
    done=true; t.join(); gate.leave(cpu.slot);
    gate.join(cpu.slot);
    gate.join(cpu.slot); // re-entry must not create a cycle
    cpu.mutex(1); cpu.mutex(1); cpu.mutex(-1);
    std::atomic<bool> released{false};
    std::thread owner([&]{
        while(!gate.requested()) std::this_thread::yield();
        cpu.park(gate,live,reinterpret_cast<uintptr_t>(stack+32),1,[]{});
        cpu.mutex(-1); released=true;
        cpu.park(gate,live,reinterpret_cast<uintptr_t>(stack+32),1,[]{});
    });
    assert(!gate.transact(false,65536,100ms,[&](bool) noexcept {return released?0:EBUSY;}));
    owner.join();
    auto wait=[&](uintptr_t key) { gate.sleep(cpu.slot,{&live,stack,sizeof(live),sizeof(stack),1,key,3,4,5}); };
    wait(42); live.rip=87; stack[1]=12; assert(!op(false)); assert(!gate.wake(cpu.slot));
    wait(43); live.rip=88; stack[1]=13; assert(op(true)==ESTALE); assert(!gate.wake(cpu.slot));
    assert(live.rip==88 && stack[1]==13); wait(42); assert(!op(true));
    assert(gate.wake(cpu.slot) && live.rip==87 && stack[1]==12); gate.leave(cpu.slot);
    puts("PASS: CPU adapter field isolation, nested callback timeout and stale root rejection");
}
