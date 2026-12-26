"""Compile the patched Vulkan guards and exercise both specialization paths."""
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = Path("gpu/shadps4/video_core/renderer_vulkan")


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs GCC and git")
class R89(unittest.TestCase):
    def test_tile_and_instance_guards(self):
        with tempfile.TemporaryDirectory() as tmp:
            for f in sorted((ROOT/"tools/android/bionic").glob("gow2018-*.patch")):
                subprocess.run(["git", "apply", *(["--recount"] if "parallel" in f.name else []),
                                "--include="+str(VK/"gow59_vertex.h"), f], cwd=tmp, check=True)
            code = r"""
#include <cassert>
#include "gow59_vertex.h"
#include "gow57_schedule.h"
int main(){
    using namespace Gow59V;
    for(unsigned lane=0;lane<64;++lane){
        int row=(lane*6554u)>>16;
        int col=int(lane)-10*row;
        assert(row==int(lane/10) && col>=0);
        assert((col<10 && row<5)==(lane<50));
    }
    for(unsigned size:{0u,3u,6433u,6434u,6435u}){
        std::vector<W> code(size,0);
        if(size>3)code[3]=1011;
        auto before=code;
        assert(!Gow57::tile89(code,0x2b5ba6df) && code==before);
        assert(!Gow57::tile89(code,0) && code==before);
    }
    assert(pipeline89(0xd5ec8e4d,0x572ce611,0));
    assert(!pipeline89(0xd5ec8e4d,0x572ce611,5));
    assert(pipeline89(0x6183e5d0,0xd2a7adbc,5));
    assert(!pipeline89(0x6183e5d0,0xd2a7adbc,1));
    assert(pipeline89(0x2213b4ba,0xd9b13d6c,5));
    assert(!pipeline89(0x2213b4ba,0x12345678,5));
    assert(pipeline89(0xeda26ff7,0x5741fa66,0));
    for(auto ps:{0u,0x347e86aau,0xa46bb9fbu})assert(!pipeline89(0xeda26ff7,ps,0));
    for(unsigned n:{0u,1u,511u,512u,10000u})
    for(unsigned instances:{0u,1u,2u})
    for(bool indirect:{true,false})for(bool square:{true,false}){
        bool direct=n && instances==1 && !indirect && !square;
        for(auto h:{0x41a05242u,0xeda26ff7u,0x6183e5d0u})
            assert(eligible89(h,instances,n,indirect,square)==direct);
        assert(eligible89(0xdc96e4e1,instances,n,indirect,square)==(direct && n>=512));
        assert(!eligible89(0x3fe585d4,instances,n,indirect,square));
    }
    std::vector<W> w{0x07230203,0x00010300,0,10,0,2u<<16|17,4427,4u<<16|15,0,2,0,4u<<16|71,3,11,43};
    note(1,2,0x6183e5d0,w);
    auto replaced=lookup(1,2,0x6183e5d0);
    assert(replaced.size()==w.size() && replaced.back()==4425 && w.back()==43);
    // Filling the new cache cannot displace an older hot module.
    constexpr W extra=0xe9c859f0;
    assert(pipeline89(extra,0x40883607,5) && !pipeline89(extra,0x40883607,0));
    assert(!pipeline89(extra,0,5) && !pipeline89(extra,0x5741fa66,5));
    assert(pipeline89(0x1f86810a,0,0) && !pipeline89(0x1f86810a,0,1));
    assert(eligible89(extra,1,3,false,false));
    assert(!eligible89(extra,2,3,false,false) && !eligible89(extra,1,3,true,false));
    assert(!eligible89(extra,1,3,false,true) && !eligible89(extra,1,0,false,false));
    for(int i=100;i<197;i++)note(1,i,extra,w);
    assert(lookup(1,100,extra).empty() && !lookup(1,101,extra).empty());
    assert(lookup(1,2,0x6183e5d0)==replaced);
    note(1,2,extra,w);
    assert(lookup(1,2,0x6183e5d0).empty() && lookup(1,2,extra)==replaced);
    note(1,2,0x6183e5d0,w);
    assert(lookup(1,2,extra).empty());
    note(1,2,0,w);
    assert(lookup(1,2,0x6183e5d0).empty());
}
"""
            subprocess.run(["g++","-std=c++20","-O2","-I"+str(Path(tmp)/VK),
                            "-I"+str(ROOT/VK),"-x","c++","-","-o","check"],
                           input=code,text=True,cwd=tmp,check=True)
            subprocess.run(["./check"],cwd=tmp,check=True,timeout=20)
