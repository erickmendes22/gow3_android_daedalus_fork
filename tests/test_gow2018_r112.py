import subprocess
import tempfile
import unittest
from pathlib import Path

VK = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/renderer_vulkan'


class Direct112(unittest.TestCase):
    def test_resolve(self):
        code = r"""
#include "gow2018_decode.h"
#include <cassert>
#include <set>
int main(){
    for(unsigned w:{640,754,854,960,1280}){
        const unsigned h=w==640?360:w==754?424:w==854?480:w==960?540:720;
        for(unsigned mode:{0,1,2}){
            auto s=Gow2018::Decode(w,h,mode==1,mode==2);
            unsigned fetch=0,store=0,guard=0,clamp=0;
            std::set<unsigned> bindings;
            for(size_t i=5;i<s.size();){
                unsigned n=s[i]>>16,op=s[i]&65535;
                assert(n && i+n<=s.size());
                if(op==71 && s[i+2]==33)bindings.insert(s[i+3]);
                if(op==12 && s[i+4]==43) ++clamp;
                fetch+=op==95; store+=op==99; guard+=op==176;
                i+=n;
            }
            assert(fetch==1 && store==(mode==1?2:1) && clamp==3);
            assert(guard==(mode==2?2:unsigned(w%8!=0)+unsigned(h%8!=0)));
            if(mode==2)assert(bindings==std::set<unsigned>({1,5}));
        }
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/'resolve'
            subprocess.run(['c++','-std=c++20','-I',VK,'-x','c++','-','-o',exe],
                           input=code,text=True,check=True)
            subprocess.run([exe],check=True)

    def test_capture_keeps_intermediate(self):
        src=(VK/'gow2018_fsr.inc').read_text()
        self.assertIn('direct112 && out.storage112 && !capture112',src)
        self.assertIn('!packed112 && !EnsureOutput112',src)
        direct=src.split('if (packed112) {')[-1].split('} else {')[0]
        self.assertIn('barrier(display,general,general',direct)
        self.assertNotIn('blitImage',direct)
