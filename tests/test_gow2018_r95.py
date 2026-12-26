"""Run the packaged barrier flush against a recording command buffer."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = Path("gpu/shadps4/video_core/renderer_vulkan")


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs C++20 and git")
class ReadEpoch(unittest.TestCase):
    def test_flush(self):
        with tempfile.TemporaryDirectory() as tmp:
            dst = Path(tmp)
            (dst/VK).mkdir(parents=True)
            files = [VK/n for n in ("vk_runtime.cpp", "vk_runtime.h", "vk_rasterizer.cpp",
                                     "vk_rasterizer.h", "gow59_sample.h")]
            for f in files[:-1]:
                shutil.copyfile(ROOT/f, dst/f)
            for patch in sorted((ROOT/"tools/android/bionic").glob("gow2018-*.patch")):
                subprocess.run(["git", "apply", *(["--recount"] if "parallel" in patch.name else []),
                                *["--include="+str(f) for f in files], patch], cwd=dst, check=True)
            cpp, header, raster, rh, sample = [(dst/f).read_text() for f in files]
            self.assertIn("FlushBarriers(bool read_only_bindings = false)", header)
            self.assertIn("bool read_only_bindings95{}", rh)
            self.assertEqual(raster.count("FlushBarriers(read_only_bindings95)"), 4)
            self.assertIn("if (uses_dma) {\n        read_only_bindings95 = false;", raster)
            self.assertIn("if (desc.is_written || (desc.IsSpecial()", raster)
            submit = raster.split("scheduler.SetSubmitCallback(",1)[1].split("});",1)[0]
            self.assertIn("runtime.FlushBarriers();", submit)
            body = cpp[cpp.index("static bool RetainReaders95"):cpp.rindex("} // namespace Vulkan")]
            (dst/"test.cpp").write_text(r"""
#include <bits/stdc++.h>
#include "gpu/shadps4/video_core/renderer_vulkan/gow59_sample.h"
using u32=uint32_t;
using u64=uint64_t;
namespace vk {
struct PipelineStageFlagBits2 {enum : unsigned {eNone=0,eAllGraphics=1,eComputeShader=2};};
struct AccessFlagBits2 {enum : unsigned {eNone=0};};
struct ImageMemoryBarrier2 {unsigned serial;};
struct MemoryBarrier2 {unsigned srcStageMask=0,srcAccessMask=0,dstAccessMask=7;};
struct DependencyInfo {
 unsigned memoryBarrierCount=0;
 const MemoryBarrier2* pMemoryBarriers=nullptr;
 unsigned imageMemoryBarrierCount=0;
 const ImageMemoryBarrier2* pImageMemoryBarriers=nullptr;
};
struct CommandBuffer {
 static inline std::vector<unsigned> images;
 static inline std::vector<MemoryBarrier2> memory;
 void pipelineBarrier2(const DependencyInfo& d){
  if(d.memoryBarrierCount)memory.push_back(*d.pMemoryBarriers);
  for(unsigned i=0;i<d.imageMemoryBarrierCount;i++)images.push_back(d.pImageMemoryBarriers[i].serial);
 }
};
}
struct Scheduler {
 void EndRendering(){}
 auto RecordData(std::span<const vk::ImageMemoryBarrier2> d){
  return std::vector<vk::ImageMemoryBarrier2>(d.begin(),d.end());
 }
 std::vector<std::function<void(vk::CommandBuffer)>> pending;
 template<class F>void Record(F f){pending.push_back(f);}
 void run(){for(auto& f:pending)f({});pending.clear();}
};
struct GpuProfiler {
 static GpuProfiler* Get(){static GpuProfiler p;return &p;}
 bool Records(Scheduler*){return true;}
 void NoteBarrier(unsigned,bool){}
 bool InTail(){return false;}
 u64 Current(){return 0;}
 template<class F>void Mark(u64,F){}
 void Resume(u64){}
 bool Sampling(){return true;}
 bool War59(){return true;}
 Vulkan::Sample59 row;
 auto& Row59(){return row;}
};
struct Runtime {
 Scheduler scheduler;
 vk::MemoryBarrier2 memory_barrier;
 std::vector<vk::ImageMemoryBarrier2> image_barriers;
 struct Tracker {int clears=0;void Clear(){++clears;}} barrier_tracker;
 unsigned access_epoch=1,retained_reads95=0;
 void BeforeImageAccess(){}
 void FlushBarriers(bool read_only_bindings=false);
};
""" + body + r"""
int main(int argc,char**){
 const bool active=argc==2;
 auto& mem=vk::CommandBuffer::memory;
 auto& imgs=vk::CommandBuffer::images;
 Runtime r;
 r.FlushBarriers();
 assert(r.scheduler.pending.empty());
 for(unsigned i=0;i<9;++i){
  r.memory_barrier.srcStageMask|=1u<<(i%2);
  r.image_barriers.push_back({i});
  r.FlushBarriers(true);
  assert(r.image_barriers.empty());
  if(active && i<8){
   assert(r.barrier_tracker.clears==0 && r.access_epoch==1 && r.retained_reads95==i+1);
  }
 }
 r.scheduler.run();
 assert(mem.size()==(active?1:9) && mem.back().srcStageMask==(active?3:1));
 assert(GpuProfiler::Get()->row.retained95==(active?8:0));
 assert(r.retained_reads95==0);
 for(unsigned i=0;i<9;i++)assert(imgs.at(i)==i);
 for(unsigned src=0;src<8;src++)for(unsigned write=0;write<2;write++)
 for(bool readOnly:{true,false})for(bool image:{true,false}){
  Runtime t;
  const auto base=mem.size(),n=imgs.size();
  t.memory_barrier.srcStageMask=src;
  t.memory_barrier.srcAccessMask=write;
  if(image)t.image_barriers={{91},{92}};
  t.FlushBarriers(readOnly);
  const bool keep=active && src>0 && src<4 && !write && image && readOnly;
  assert(t.memory_barrier.srcStageMask==(keep?src:0));
  t.scheduler.run();
  assert(mem.size()==base+bool(src&&!keep));
  assert(imgs.size()==n+2*image);
  if(image)assert(imgs[n]==91 && imgs[n+1]==92);
  t.FlushBarriers();
  t.scheduler.run();
  assert(mem.size()==base+bool(src));
  if(src){
   assert(mem.back().srcStageMask==src && mem.back().srcAccessMask==write);
   assert(mem.back().dstAccessMask==(write?7:0));
  }
 }
 // Exercise mixed binds, transitions, transfer boundaries and submits.
 // A later writer must wait on all retained readers, including the other stage.
 std::mt19937 rng(95);
 for(unsigned frame=0;frame<256;++frame){
  Runtime rt;
  unsigned readers=0, writes=0;
  for(unsigned j=0;j<200;++j){
   const unsigned stage=1u<<(rng()%2);
   const bool writer=rng()%5==0, transition=rng()%3==0, submit=rng()%31==0;
   if(transition)rt.image_barriers.push_back({frame*200+j});
   const auto m=mem.size(), count=imgs.size();
   if(writer || transition || submit || writes)rt.FlushBarriers(!writer && !submit);
   rt.scheduler.run();
   assert(imgs.size()==count+transition);
   if(transition)assert(imgs.back()==frame*200+j);
   if(mem.size()>m){
    assert(mem.back().srcStageMask==readers && mem.back().srcAccessMask==writes);
    readers=writes=0;
   }
   if(writer || submit)assert(!readers);
   assert(!writes);
   readers|=stage;
   writes=writer;
   rt.memory_barrier.srcStageMask|=stage;
   rt.memory_barrier.srcAccessMask|=writer;
  }
  rt.FlushBarriers();
  rt.scheduler.run();
  assert(mem.back().srcStageMask==readers && mem.back().srcAccessMask==writes);
  assert(!rt.memory_barrier.srcStageMask && !rt.retained_reads95);
 }
 // Shader reads, then a conflicting writer, then a transfer or submit.
 Runtime w;
 w.memory_barrier.srcStageMask=1;
 w.image_barriers={{100}};
 w.FlushBarriers(true);
 w.memory_barrier.srcStageMask|=2;
 w.FlushBarriers(false);
 w.scheduler.run();
 assert(mem.back().srcStageMask==(active?3:2));
 assert(w.retained_reads95==0);
 w.memory_barrier={2,1,7};
 w.image_barriers={{101}};
 w.FlushBarriers(true);
 w.scheduler.run();
 assert(mem.back().srcAccessMask==1 && mem.back().dstAccessMask==7);
}
""")
            subprocess.run(["g++","-std=c++20","-O2","-Werror=format","test.cpp","-o","test"],
                           cwd=dst,check=True)
            env = dict(os.environ)
            for key in ("GOW2018_LAYOUT57","GOW2018_DISABLE_RETAIN95"):
                env.pop(key,None)
            subprocess.run(["./test"],cwd=dst,check=True,env=env)
            env["GOW2018_LAYOUT57"]="1"
            subprocess.run(["./test","on"],cwd=dst,check=True,env=env)
            env["GOW2018_DISABLE_RETAIN95"]="1"
            subprocess.run(["./test"],cwd=dst,check=True,env=env)
