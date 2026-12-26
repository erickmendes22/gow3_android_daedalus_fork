"""Verify the production wait decision and sampler cache in a host fixture."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VC = Path("gpu/shadps4/video_core")


def between(text, start, end):
    a=text.index(start)
    return text[a:text.index(end,a)]


STUB=r"""
#include <bits/stdc++.h>
using namespace std;
using u32=uint32_t;using u64=uint64_t;using VAddr=u64;
enum class PM4Predicate{PredDisable,PredEnable};
template<class T>struct F{T v{};T Value()const{return v;}};
struct PM4CmdWaitRegMem{
    enum class Engine{Me,Pfp}; enum class MemSpace{Memory,Register}; enum class Function{Equal,Other};
    F<Engine> engine;F<MemSpace> mem_space;F<Function> function;
    struct {F<PM4Predicate> predicate;}header;
    F<u32> swap;u32 ref=0,mask=~0u;u64 addr=0x1000;
    template<class T>T Address()const{return addr;}
    bool TestValue(u32 v)const{return (v & mask)==ref;}
};
struct Fence{u64 address,data;u32 num_bytes;u64 position;bool release;u32 source_queue;};
"""


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs GCC and git")
class Regression(unittest.TestCase):
    def test_forward_and_hot_cache(self):
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)
            files=[VC/name for name in ("amdgpu/liverpool.cpp","texture_cache/texture_cache.cpp",
                                         "texture_cache/texture_cache.h")]
            for f in files:
                (p/f).parent.mkdir(parents=True,exist_ok=True)
                shutil.copyfile(ROOT/f,p/f)
            for patch in sorted((ROOT/"tools/android/bionic").glob("gow2018-*.patch")):
                subprocess.run(["git","apply",*(["--recount"] if "parallel" in patch.name else []),
                                 *["--include="+str(f) for f in files],patch],cwd=p,check=True)
            cpu,cache,h=[(p/f).read_text() for f in files]
            forward=between(cpu,"template<class Fence>\nbool ForwardRelease86","struct ComputeLabel")
            lookup=between(cache,"    auto& hot = hot_samplers86","    const auto [it, new_sampler]")
            remember=between(cache,"    hot = {hash, gc_tick","\n}")
            clear=between(cache,"        hot_samplers86[hash %","        samplers.erase(hash);")
            copy=between(cpu,"static inline void CopyRegisterWords92","void Liverpool::ApplyGraphicsRegisterPacket")
            self.assertEqual(cpu.count("CopyRegisterWords92("),7)
            code=STUB+forward+"using u8=uint8_t;\n"+copy+r"""
namespace vk{using Sampler=u64;}
struct Cache{
""" +between(h,"    struct HotSampler86","    std::mutex samplers_mutex;")+r"""
 u64 gc_tick=0,miss=0;
 struct Entry{u64 handle;u64 Handle(){return handle;}};
 map<u64,Entry> backing;
 u64 get(u64 hash){
""" +lookup+r"""
    ++miss;
    auto it=backing.find(hash);assert(it!=backing.end());
""" + remember+r"""
 }
 void evict(u64 hash){
""" +clear+r"""
    backing.erase(hash);
 }
};
int main(){
    mt19937_64 gen(86);
    for(int i=0;i<100000;i++){
        Fence f{0x1000,gen(),(i&1)?4u:8u,29,true,4};
        PM4CmdWaitRegMem w;
        w.addr+=((i>>1)&1)*4;w.mask=gen()|1;
        w.ref=(f.data>>((w.addr-0x1000)*8))&w.mask;
        auto ok=[&](){return ForwardRelease86(w,f,4,29);};
        assert(ok()==(w.addr==0x1000||f.num_bytes==8));
        w.ref^=1;assert(!ok());w.ref^=1;
        assert(!ForwardRelease86(w,f,3,29)&&!ForwardRelease86(w,f,4,30));
        f.release=false;assert(!ok());f.release=true;
        w.function.v=PM4CmdWaitRegMem::Function::Other;assert(!ok());w.function.v={};
        w.header.predicate.v=PM4Predicate::PredEnable;assert(!ok());w.header.predicate.v={};
        w.engine.v=PM4CmdWaitRegMem::Engine::Pfp;assert(!ok());w.engine.v={};
        w.mem_space.v=PM4CmdWaitRegMem::MemSpace::Register;assert(!ok());w.mem_space.v={};
        w.swap.v=1;assert(!ok());w.swap.v=0;
        w.addr=0xffc;assert(!ok());w.addr=0x1002;assert(!ok());w.addr=0x1008;assert(!ok());
    }
    // Check bitwise equality and both guard regions, including unaligned
    // sources, for graphics and compute register packet widths.
    array<u8,2048> src{},dst{},reference{};
    for(auto& b:src)b=gen();
    for(unsigned words=0;words<=384;words++){
        for(unsigned off=0;off<16;off++){
            auto from=src.data()+src.size()-4*words-off;
            dst.fill(0xac);reference=dst;
            memcpy(reference.data()+off,from,4*words);
            CopyRegisterWords92(dst.data()+off,from,words);
            assert(dst==reference);
        }
    }
    Cache c;
    for(u64 i=0;i<256;i++)c.backing[i]={i+1};
    for(int i=0;i<100000;i++){
        u64 k=gen()%256;
        if(i%9==0){c.evict(k);c.backing[k]={u64(i+1000)};}
        assert(c.get(k)==c.backing.at(k).handle);
        auto old=c.miss;
        assert(c.get(k)==c.backing.at(k).handle&&old==c.miss);
        if(i%17==0){++c.gc_tick;c.get(k);assert(old+1==c.miss);}
    }
}
"""
            subprocess.run(["g++","-std=c++20","-O2","-x","c++","-","-o","check"],
                           input=code,text=True,cwd=p,check=True)
            subprocess.run(["./check"],cwd=p,check=True,timeout=15)
