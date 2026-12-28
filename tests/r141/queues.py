"""Run with the private output directory from tests/r138/layers.py."""
import sys, subprocess as sp
from pathlib import Path
out=Path(sys.argv[1]).resolve()
v=out/'candidate/gpu/shadps4/video_core'
d=v/'renderer_vulkan'
src=(d/'vk_swapchain_ahb.cpp').read_text()
sched=(d/'vk_scheduler.cpp').read_text().split('void Scheduler::SubmitExecution(')[1]
ordered=['serial141{','before_end141(info)','SyncRecording();','WaitHostCopies();','current_cmdbuf.end()',
         'work_semaphore.Wait(', 'lk{submit_mutex}', 'on_submit(info)', 'queue140.submit(', 'lk.unlock()',
         'AllocateWorkerCommandBuffers();','Boundary141(signal_value)']
pos=[sched.index(x) for x in ordered]
assert sorted(pos)==pos
assert src.count('device.waitIdle()')==1 and 'Scheduler::submit_mutex' in src
assert src.index('consumer141->Wait(')<src.index('importSemaphoreFdKHR')
assert src.index('consume.AddWait(')<src.index('scheduler.Flush(consume)')<src.index('scheduler.Wait(consumed)')
present=(d/'vk_presenter.cpp').read_text()
assert present.count('Gow140::Stop("present fence"')==2
assert 'present_scheduler.Finish();' not in present.split('void Presenter::PresentLoadingFrame()')[1].split('void Presenter::Present(')[0]
code=r"""
#include <algorithm>
#include <array>
#include <cassert>
#include <deque>
#include <vector>
#include "amdgpu/gow138_wait.h"
using u64=std::uint64_t;
""" + src[src.index('template<class Free,'):src.index('} // namespace\n\nSwapchain::Swapchain')] + r"""
struct Buffer { int release_fd; };
struct Label {bool release; unsigned source_queue; u64 address; unsigned num_bytes; u64 position;};
int main(){
    AmdGpu::Gate141 g;
    std::deque<Label> p{{true,1,64,8,10},{true,1,96,4,20}};
    auto none=[](u64){return false;};
    assert(!g.Accept(p,1,68,4,none) && g.overlap==1 && p.size()==2);
    assert(!g.Accept(p,2,128,4,none) && g.foreign==1);
    assert(g.Accept(p,1,68,4,[](u64 pos){return pos<=10;}) && p.size()==1);
    p.push_back({false,1,112,4,30});
    assert(!g.Accept(p,1,96,8,[](u64 pos){return pos<=20;}) && !p.front().release);
    p={{true,1,32,4,10},{true,1,40,8,20},{true,1,48,8,30},{true,1,56,4,40}};
    assert(!g.Accept(p,1,128,4,none) && g.full==1);
    assert(g.Accept(p,1,128,4,[](u64 pos){return pos==10;}) && p.size()==3);
    for(unsigned n=2;n<=8;n++){
        for(unsigned mask=0;mask<(1u<<n);++mask){
            std::vector<Buffer> b;
            std::deque<unsigned> q;
            for(unsigned i=0;i<n;i++){q.push_back(i);b.push_back({int(i)});}
            PreferReady141(q,b,[&](int fd){return mask&(1u<<fd);});
            assert(q.front()==(mask?__builtin_ctz(mask):0u));
            auto copy=q; std::sort(copy.begin(),copy.end());
            for(unsigned i=0;i<n;i++)assert(copy[i]==i);
            b[q.back()].release_fd=-1;
            PreferReady141(q,b,[](int){return false;});
            assert(b[q.front()].release_fd==-1);
        }
        std::vector<u64> ticks(n);
        std::vector<unsigned> sem(n);
        for(unsigned i=0;i<n;i++)sem[i]=i;
        std::array<u64,8> last{};
        u64 done=0;
        for(u64 t=1;t<=2048;t++){
            unsigned index=(t*t+3)%n,slot=AcquireSlot141(ticks,index,done);
            if(ticks[slot]>done) {
                assert(*std::min_element(ticks.begin(),ticks.end())==ticks[slot]);
                done=ticks[slot];
            }
            std::swap(ticks[slot],ticks[index]);
            std::swap(sem[slot],sem[index]);
            assert(last[sem[index]]<=done);
            last[sem[index]]=ticks[index]=t;
        }
    }
}
"""
exe=out/'queues141'
sp.run(['g++','-std=c++20','-O2','-pthread','-I',v,'-x','c++','-','-o',exe],input=code,text=True,check=True)
sp.run([exe],timeout=10,check=True)
print('Shared queue order, release guards, AHB readiness and semaphore reuse checks passed')
