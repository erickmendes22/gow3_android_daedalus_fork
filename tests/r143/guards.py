"""Validate FIFO reuse and suspended waits on the applied Android sources."""
from pathlib import Path
import subprocess as sp,sys
out=Path(sys.argv[1]).resolve()
v=out/'candidate/gpu/shadps4/video_core'
a=v/'amdgpu'
src=(a/'liverpool.cpp').read_text()
gfx,asc=src.split('Liverpool::Task Liverpool::ProcessCompute(')
assert gfx.index('if (hazard143()) rasterizer->DrainDrawPipe') < gfx.index('PendingFenceValue(wait_reg_mem')
assert 'if (hazard143()) return false;' in gfx
assert 'if (armed139 || hazard143())' in gfx
assert asc.index('flow143.Hazard') < asc.index('ForwardRelease86(')
assert asc.index('RunInOrder(&WriteComputeLabel') < asc.index('flow143.Published(')
assert 'if (rasterizer->DrawPipeIdle() || independent142())' in asc
assert 'flow143 = {}' not in src
code=r"""
#include "gow138_wait.h"
#include <atomic>
#include <cassert>
#include <deque>
#include <thread>
#include <cstdint>
using namespace AmdGpu;
using u64=std::uint64_t;
struct Fence {bool release; unsigned source_queue; u64 address; unsigned num_bytes; u64 position;};
int main(){
    Poll138 poll;
    Flow143 flow;
    auto sleeping=[](){return true;};
    poll.Arm(2,sleeping);
    assert(!flow.CanLend(poll,6,1) && flow.CanLend(poll,7,1));
    assert(!flow.CanLend(poll,2,1) && !flow.CanLend(poll,0,1));
    for (unsigned bytes:{4u,8u}){
        for (unsigned q:{0u,1u}){
            std::deque<Fence> p{{true,q,4096,bytes,10}};
            std::atomic<u64> done{0},word{0};
            std::atomic<unsigned> interrupts{0};
            auto reached=[&](u64 x){return done.load(std::memory_order_acquire)>=x;};
            assert(flow.Pair(p,4096,bytes,10,reached));
            assert(!flow.Pair(p,4096,bytes,11,reached));
            assert(!flow.Pair(p,4096,12-bytes,10,reached));
            assert(!flow.Pair(p,4096+bytes/2,bytes,10,reached));
            p[0].release=false;assert(!flow.Pair(p,4096,bytes,10,reached));
            p[0].release=true;
            p.push_back(p.front());assert(!flow.Pair(p,4096,bytes,10,reached));p.pop_back();
            flow.Published(4096,bytes,20);
            std::atomic<bool> proceed{false};
            std::jthread worker([&]{
                word=1; ++interrupts;done.store(10,std::memory_order_release);
                while(!proceed.load()) std::this_thread::yield();
                word=2; ++interrupts;done.store(20,std::memory_order_release);
            });
            while(!reached(10)) std::this_thread::yield();
            assert(word==1 && interrupts==1);
            assert(flow.Hazard(4096,reached));
            assert(flow.Hazard(4096+bytes-4,reached));
            assert(!flow.Hazard(4092,reached) && !flow.Hazard(4096+bytes,reached));
            assert(!flow.Pair(p,4096,bytes,10,reached));
            proceed=true;worker.join();
            assert(!flow.Hazard(4096,reached) && !flow.end);
            assert(word==2 && interrupts==2);
        }
    }
}
"""
exe=out/'guards143'
sp.run(['g++','-std=c++20','-pthread','-O2','-I',a,'-x','c++','-','-o',exe],input=code,text=True,check=True)
sp.run([exe],timeout=10,check=True)
print('R143 pair bounds, alias guards, ordered notifications and peer checks passed')
