import pathlib, subprocess, unittest, tempfile
ROOT = pathlib.Path(__file__).resolve().parents[1]
class R57(unittest.TestCase):
    def test_scheduler_and_windows(self):
        with tempfile.TemporaryDirectory() as td:
            exe=pathlib.Path(td)/'check57'
            subprocess.run(['g++','-std=c++20','-I',str(ROOT),'-x','c++','-','-o',str(exe)],
                           text=True,check=True,input=r"""
#include <cassert>
#include "gpu/shadps4/video_core/renderer_vulkan/gow57_schedule.h"
#include "gpu/shadps4/video_core/buffer_cache/gow57_stream.h"
int main(){
    Gow57::Stream stream;
    assert(stream.length(0,64,1024)==64);
    assert(stream.length(64,64,1024)==64);
    assert(stream.length(128,64,1024)==128);
    for(unsigned i=0;i<1024;i++)
        assert((i&~63u)+stream.length(i,64,1024)<=1024);
    using W=Gow57::W;
    for(auto row:Gow57::entries){
        std::vector<W> words{0x07230203,0x10000,0,12,0,
           (5u<<16)|128,1,5,3,4,(5u<<16)|128,1,6,4,3,
           (5u<<16)|128,1,7,5,6,(3u<<16)|62,2,7};
        auto copy=words;
        Gow57::order(copy,row.mode);
        assert(copy.size()==words.size() && copy[17]==7 && copy[22]==7);
        assert((copy[7]==5 && copy[12]==6)||(copy[7]==6 && copy[12]==5));
        Gow57::prepare(words,row.shader);
        assert(words[7]==5);
    }
}
""")
            subprocess.run([str(exe)],check=True)
