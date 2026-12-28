"""Run with the output directory of tests/r138/layers.py. Host, no Vulkan device."""
from pathlib import Path
import sys, subprocess as sp, signal, resource
out=Path(sys.argv[1]).resolve()
core=out/'candidate/gpu/shadps4/video_core'
cache=(core/'buffer_cache/buffer_cache.cpp').read_text()
header=(core/'buffer_cache/buffer_cache.h').read_text()
backing=header[header.index('    struct Backing :'):header.index('    IntervalList<Backing>')]
sched=(core/'renderer_vulkan/vk_scheduler.cpp').read_text()
assert sched.index('std::unique_lock lk{submit_mutex}') < sched.index('on_submit(info)') < sched.index('queue140.submit(')
assert cache.index('Gow140::Checked(entry')<cache.index('queue.bindSparse')<cache.index('info.AddWait(signal_sema')
assert 'backing.offset = memory_offset >> block_shift;' in cache
assert '(backing.offset + (start - backing.start)) << block_shift' in cache
source=r"""
#include "gow140_trace.h"
#include "amdgpu/gow138_wait.h"
#include <cassert>
#include <functional>
#include <deque>
#include <cstring>
#include <condition_variable>
using u64=std::uint64_t;
struct Interval {u64 start,end;};
namespace vk {using DeviceMemory=u64;}
""" + backing + r"""
struct Fence {u64 before140, position, address, num_bytes; unsigned source_queue;
    bool release=true,interrupt140=false;};
int main(int argc,char**argv){
    using namespace Gow140;
    using namespace AmdGpu;
    Backing b{{10,20},1,4};
    for(unsigned shift:{12u,16u}) {
        const auto left=b.SubRange(10,15), right=b.SubRange(15,20);
        assert(left.CanMergeWith(right) && (right.offset<<shift)==9ull<<shift);
        auto other=right; other.memory=2; assert(!left.CanMergeWith(other));
    }
    std::deque<Fence> f{{0,40,128,8,2},{40,80,192,4,2}};
    assert(Prefix140(f,2,132,80)==40 && !Prefix140(f,2,192,80));
    assert(!Prefix140(f,1,132,80) && !Prefix140(f,2,132,81));
    f.back().before140=64; assert(!Prefix140(f,2,132,80));
    f.back().before140=40;f.back().interrupt140=true;assert(!Prefix140(f,2,132,80));
    f.back().interrupt140=false; f.back().address=132; assert(!Prefix140(f,2,132,80));
    assert(!Batch138(f,2,128,8));
    f.assign(4,f.front());assert(!Batch138(f,2,256,4));
    Views views{{10,11,12,13,14},8,31};
    views.Observe(15,"other");assert(views.pending==31);
    views.Observe(13,"sample");assert(views.pending==23);
    Poll138 p; p.retry=true; p.adapt140=true;
    std::mutex m;
    struct Timeout {
        int calls{};
        void wait_for(std::unique_lock<std::mutex>& lock, std::chrono::microseconds t,
                                      std::function<bool()> changed){
            assert(lock.owns_lock() && !changed() && t.count()==20); ++calls;
        }
    } cv;
    auto tick=[&](unsigned id,bool changed=false){p.After(id,3,m,cv,[&]{return changed;});};
    for(int i=0;i<520;i++)tick(0);
    assert(!cv.calls);
    tick(1); assert(cv.calls==1);
    for(int i=0;i<96;i++)tick(i&1);
    assert(cv.calls==2);
    auto ready=[] {return false;};
    p.Arm(1,ready); assert(!p.Blocked(1) && !p.stalled140);
    for(int i=0;i<512;i++)tick(i&1,true);
    assert(cv.calls==2);
    for(unsigned i=0;i<40;++i)Checked({"draw",1,i,i+1,i},[]{return 0;});
    const auto q=std::atoi(argv[1]);
    if(q==1)Stop("before", -4, 41, 39);
    Checked({"sparse",Word(q==3?2:1),40,7,39},[&]{return q==2 || q==3?-4:0;});
    std::fprintf(stderr,"consumer-added-wait\n");
    assert(cursor==41);
}
"""
exe=out/'safety140'
sp.run(['g++','-std=c++20','-O2','-pthread','-I',core,'-x','c++','-','-o',exe],input=source,text=True,check=True)
resource.setrlimit(resource.RLIMIT_CORE,(0,0))
for case in range(4):
    r=sp.run([exe,str(case)],capture_output=True,text=True,timeout=5)
    assert r.returncode==(-signal.SIGABRT if case else 0),r.stderr
    assert ('consumer-added-wait' in r.stderr)==(case==0)
    if case:
        assert r.stderr.count('GOW140 seq=')==32 and 'result=-4' in r.stderr
        if case>1: assert f'sparse q={2 if case==3 else 1}' in r.stderr
print('backing, prefix guards, observer, progress, failure before and during shared/separate submit passed')
