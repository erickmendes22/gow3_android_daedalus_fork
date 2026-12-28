"""Check production label and pending-write guards without a driver."""
from pathlib import Path
import sys,subprocess as sp
out=Path(sys.argv[1]).resolve()
v=out/'candidate/gpu/shadps4/video_core'
a=(v/'amdgpu/liverpool.cpp').read_text()
d=v/'renderer_vulkan'
h=(d/'vk_rasterizer.h').read_text()
release=a[a.index('void WriteComputeLabel('):a.index('void SignalEop(')]
label=a[a.index('struct ComputeLabel {'):a.index('bool CanQueueLabel(')]
poll=h[h.index('    bool IndependentPoll142('):h.index('    /// Stage A: guest memory',h.index('    bool IndependentPoll142('))]
assert 'rasterizer->RunInOrder(&WriteComputeLabel' in a
assert 'rasterizer->NotePendingGpuWrite(label.address, label.bytes)' in a
present=(d/'vk_presenter.cpp').read_text().split('void Presenter::Present(Frame*')[1]
tail=present.split('scheduler.Flush(info);')[-1].split('Frame* Presenter::GetRenderFrame()')[0]
assert 'frame->' not in tail
assert tail.index('if (early142) free_frame();')<tail.index('swapchain.Present(scheduler, blit_tick)')<tail.index('if (!early142) free_frame();')
assert 'if (!is_reusing_frame)' in present and 'device.waitForFences(frame->present_done' in present
assert 'scheduler.Wait(consumed)' in (d/'vk_swapchain_ahb.cpp').read_text()
source=r"""
#include <bits/stdc++.h>
using namespace std;
using VAddr=uint64_t;using u64=uint64_t;using u8=uint8_t;using u32=uint32_t;
static string trace;
static bool backing;
static u64 value,expected;
namespace Gow3WriteLog{
constexpr auto Fence=1;
void Note(VAddr,const void*,u32,int){trace+="N";}
}
namespace GowGraphicsLog{atomic<u64> irqDone{};}
namespace Core{
struct Memory{
 static Memory* Instance(){static Memory m;return &m;}
 bool TryWriteBacking(void* p,const void* src,u32 bytes){
  trace+="W";if(backing)memcpy(p,src,bytes);return backing;
 }
};
}
namespace Platform{
enum class InterruptId:unsigned {};
struct IrqC{
 static IrqC* Instance(){static IrqC m;return &m;}
 void Signal(InterruptId id){assert(unsigned(id)==2&&value==expected);trace+="I";}
};
}
namespace Vulkan{
struct Rasterizer{
 bool draw_pipe=true,stage=true,overlap=false;
 struct{bool deferred=false;bool HasDeferredSignals(){return deferred;}}scheduler;
 bool OnStageA(){return stage;}
 bool PendingWriteOverlaps(u64 addr,u64 n){assert(n==4);return overlap;}
 void WaitHostCopies(){trace+="C";}
 void WaitDeferredSignals(){trace+="D";}
 void ProcessDownloadImages(){trace+="P";}
""" + poll + r"""
};
}
""" +label+release+r"""
int main(){
 Vulkan::Rasterizer v;
 assert(v.IndependentPoll142(4096));
 assert(!v.IndependentPoll142(4097)&&!v.IndependentPoll142(0)&&!v.IndependentPoll142(1ULL<<39));
 v.overlap=true;assert(!v.IndependentPoll142(4096));v.overlap=false;
 v.scheduler.deferred=true;assert(!v.IndependentPoll142(4096));v.scheduler.deferred=false;
 v.stage=false;assert(!v.IndependentPoll142(4096));
 for(bool b:{true,false})for(unsigned n:{4,8})for(bool irq:{false,true}){
  trace.clear();backing=b;value=~0ull;
  ComputeLabel l{reinterpret_cast<u64>(&value),0x123456789abcdef0ull,n,2,irq};
  expected=n==4?0xffffffff9abcdef0ull:l.value;
  WriteComputeLabel(v,reinterpret_cast<u8*>(&l));
  assert(value==expected&&trace==(irq?"CDPNWI":"CDPNW"));
 }
 assert(GowGraphicsLog::irqDone.load()==4);
}
"""
exe=out/'guards142'
sp.run(['g++','-std=c++20','-pthread','-O2','-x','c++','-','-o',exe],input=source,text=True,check=True)
sp.run([exe],timeout=5,check=True)
print('R142 label visibility, interrupts, poll hazards and frame publication passed')
