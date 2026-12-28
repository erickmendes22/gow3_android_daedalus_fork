"""Exercise actual queued store callback, eligibility and specialization guards."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VC = Path("gpu/shadps4/video_core")


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs GCC and git")
class R84(unittest.TestCase):
    def test_compute_completion_and_shader(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            cpu = VC / "amdgpu/liverpool.cpp"
            vertex = VC / "renderer_vulkan/gow59_vertex.h"
            (p/cpu).parent.mkdir(parents=True)
            shutil.copyfile(ROOT/cpu, p/cpu)
            # Follow the renderer build. Lexical order puts r138 before r54.
            bionic = ROOT/"tools/android/bionic"
            plan = (bionic/"build_gpu.sh").read_text()
            patches = list(bionic.glob("gow2018-*.patch"))
            self.assertTrue(patches)
            for f in sorted(patches, key=lambda p: plan.index("="+p.relative_to(ROOT).as_posix())):
                subprocess.run(["git","apply",*(["--recount"] if "parallel" in f.name else []),
                                "--include="+str(cpu),"--include="+str(vertex),f],cwd=p,check=True)
            src = (p/cpu).read_text()
            callback = src[src.index("struct ComputeLabel {"):src.index("void SignalEop(")]
            code = r"""
#include <bits/stdc++.h>
#include "gpu/shadps4/video_core/renderer_vulkan/gow59_vertex.h"
using namespace std;
using u64=uint64_t; using u32=uint32_t; using u8=uint8_t; using VAddr=u64;
enum class DataSelect{Data32Low,Data64,GpuClock64,GdsMemStore,PerfCounter};
enum class InterruptSelect{None,IrqWhenWriteConfirm,IrqUndocumented,Other};
enum class PM4Predicate{PredDisable,PredEnable};
template<class T>struct F{T v{};T Value()const{return v;}};
struct PM4CmdReleaseMem {
 struct {F<PM4Predicate> predicate;} header;
 F<DataSelect> data_sel; F<InterruptSelect> int_sel; F<u32> dst_sel;
 VAddr address=4096;
 template<class T>T Address()const{return address;}
};
namespace GowGraphicsLog {atomic<int> otherData{},otherIrq{},badAddress{},irqDone{};}
int state;bool mapped;u64 dest,expected;
namespace Vulkan{struct Rasterizer{
 void WaitHostCopies(){assert(state++==0);}
 void WaitDeferredSignals(){assert(state++==1);}
 void ProcessDownloadImages(){assert(state++==2);}
};}
namespace Core{struct Memory{
 static Memory* Instance(){static Memory m;return &m;}
 bool TryWriteBacking(void*d,void*s,u32 n){assert(state++==4);if(mapped)memcpy(d,s,n);return mapped;}
};}
namespace Gow3WriteLog{enum{Fence};void Note(VAddr,void*,u32,int){assert(state++==3);}}
namespace Platform{using InterruptId=u32;struct IrqC{
 static IrqC* Instance(){static IrqC i;return &i;}
 void Signal(u32 p){assert(p==7&&state++==5&&dest==expected);}
};}
""" + callback + r"""
int main(){
 for(int d=0;d<5;d++)for(int i=0;i<4;i++)for(int p=0;p<2;p++)for(int t=0;t<4;t++)
 for(u64 a:array<u64,6>{0,4096,4100,4101,1ull<<39,(1ull<<39)-8}){
   PM4CmdReleaseMem x;x.address=a;x.header.predicate.v=PM4Predicate(p);
   x.dst_sel.v=t;x.int_sel.v=InterruptSelect(i);x.data_sel.v=DataSelect(d);
   assert(CanQueueLabel(x)==(d<2&&i<3&&!p&&t<2&&a&&a<(1ull<<39)&&a%(d?8:4)==0));
 }
 Vulkan::Rasterizer r;
 for(unsigned i=0;i<10000;i++){
   state=0;mapped=i&1;dest=~u64(0);
   ComputeLabel label{(u64)&dest,0x1246789100000000ull+i,(i&2)?4u:8u,7,bool(i&4)};
   expected=label.bytes==8?label.value:(0xffffffff00000000ull|i);
   u8 owned[sizeof(label)];memcpy(owned,&label,sizeof label);label={};
   WriteComputeLabel(r,owned);assert(dest==expected&&state==5+bool(i&4));
 }
 using namespace Gow59V;
 for(auto id:{0xdc96e4e1u,0x62a8f3dcu,0xd81b9b00u,0x43139654u})assert(selected(id));
 assert(!selected(0)&&eligible(1,512,false,false)&&!eligible(1,511,false,false));
 assert(!eligible(2,9999,false,false)&&!eligible(1,9999,true,false)&&!eligible(1,9999,false,true));
 vector<W> w{0x07230203,0x00010300,0,10,0,2u<<16|17,4427,4u<<16|15,0,2,0,4u<<16|71,3,11,43};
 auto orig=w;assert(specialize(w)&&w.back()==4425&&!specialize(w));
 orig[6]=0;assert(!specialize(orig));
}
"""
            subprocess.run(["g++","-std=c++20","-O2","-x","c++","-","-o","check"],
                           input=code,text=True,cwd=p,check=True)
            subprocess.run(["./check"],cwd=p,check=True,timeout=20)
