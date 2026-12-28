"""Compile the actual dispatch decisions against a minimal barrier sink."""
from pathlib import Path
import subprocess as sp
import tempfile
s=(Path(__file__).resolve().parents[2]/'gpu/shadps4/video_core/renderer_vulkan/gow2018_fsr.inc').read_text()
reads=s[s.index('const auto readInput126'):s.index('runtime.FlushBarriers()',s.index('const auto readInput126'))]
transition=s[s.index('if (rgbLayout == general)'):s.index('cmd.pipelineBarrier2',s.index('if (rgbLayout == general)'))]
src='''
#include <cassert>
namespace vk {
enum class ImageLayout {eGeneral};
enum class PipelineStageFlagBits2 {all,eComputeShader};
enum class AccessFlagBits2 {all,eShaderRead,eShaderWrite};
}
using S=vk::PipelineStageFlagBits2;
using A=vk::AccessFlagBits2;
struct Runtime {
 int reads=0;
 void Transit(int* p,vk::ImageLayout,S stage,A access) {
   assert(stage==S::eComputeShader && access==A::eShaderRead);
   reads|=*p;
 }
};
struct Barrier { S srcStageMask=S::all,dstStageMask=S::all; A srcAccessMask=A::all; };
int main(){
 for(int decoded110=0;decoded110<2;++decoded110)for(int rgbLayout=0;rgbLayout<2;++rgbLayout){
   Runtime runtime;
   int x=1,y=2,z=4,general=0;
   int *c=&x,*d=&y,*m=&z;
   Barrier transitions109[2];
''' + reads + transition + '''
   assert(runtime.reads==(decoded110?6:7));
   for(int i=0;i<2;++i){
      auto b=transitions109[i];
      assert(b.srcStageMask==((rgbLayout||i)?S::all:S::eComputeShader));
      assert(b.dstStageMask==b.srcStageMask);
      assert(b.srcAccessMask==((rgbLayout||i)?A::all:A::eShaderWrite));
   }
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'barriers'
    sp.run(['g++','-std=c++20','-x','c++','-','-o',exe],input=src.encode(),check=True)
    sp.run([exe],check=True)
