"""Exercise the actual header embedded in the parallel renderer patch."""
import pathlib
import subprocess
import tempfile
import unittest

class R61DescriptorTests(unittest.TestCase):
    def test_partial_push_and_invalidators(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        patch = (root / "tools/android/bionic/gow2018-r61.patch").read_text()
        section = patch.split("diff --git a/gpu/shadps4/video_core/renderer_vulkan/gow61_desc.h", 1)[1]
        header = "\n".join(line[1:] for line in section.splitlines()
                           if line.startswith("+") and not line.startswith("+++")) + "\n"
        with tempfile.TemporaryDirectory() as t:
            t = pathlib.Path(t)
            (t / "gow61_desc.h").write_text(header)
            (t / "test.cpp").write_text(r'''
#include "gow61_desc.h"
#include <cassert>
using namespace Vulkan;
int main(){
  Desc61 d;
  std::array<Binding61,3> a{{{0,7,1,1},{1,7,1,1},{2,7,1,16}}};
  auto b=a;
  auto submit=[&](auto &defs,unsigned change, bool enabled=true){
     if(d.begin(defs,enabled))
        for(unsigned i=0;i<defs.size();++i){
           assert(d.write(defs[i],i,7,1,0));
           d.add(i==1?change:i+100); d.end_write();
        }
     return d.finish(defs);
  };
  auto x=submit(a,200);assert(!x.comparable&&x.mask==7&&x.saved_words==0);
  assert(d.key[0]==100 && d.key[1]==200 && d.key[2]==102);
  x=submit(b,201);assert(x.comparable&&x.mask==2&&x.omitted==2&&x.saved_words==2);
  assert(d.key[0]==100 && d.key[1]==201 && d.key[2]==102);
  x=submit(b,201);assert(x.comparable&&x.mask==0&&x.omitted==3&&x.saved_words==3);
  assert(d.key[0]==100 && d.key[1]==201 && d.key[2]==102);
  x=submit(b,203);assert(x.comparable&&x.mask==2&&x.omitted==2&&x.saved_words==2);
  assert(d.key[0]==100 && d.key[1]==203 && d.key[2]==102);
  b[2][3]=1; x=submit(b,201); assert(!x.comparable&&x.mask==7&&x.saved_words==0);
  d.clear();x=submit(b,201);assert(!x.comparable);
  x=submit(b,201,false);assert(!x.comparable);
  x=submit(b,202);assert(!x.comparable);
  assert(d.begin(b,true));assert(!d.write(b[0],0,7,2,0));
  assert(!d.finish(b).comparable);
}
''')
            subprocess.run(["g++","-std=c++20","-O2","-Wall","-Wextra","-Werror",
                            "-fsanitize=undefined",str(t/"test.cpp"),"-o",str(t/"test")],check=True)
            subprocess.run([str(t/"test")],check=True)

if __name__ == "__main__":
    unittest.main()
