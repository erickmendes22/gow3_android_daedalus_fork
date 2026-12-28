"""R83 CPU producer, wraparound, wakeup and register packet regression checks."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VC = Path("gpu/shadps4/video_core")
PATCHES = ROOT / "tools/android/bionic"


def section(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "requires GCC and git")
class Producer(unittest.TestCase):
    def test_ring_and_registers(self):
        with tempfile.TemporaryDirectory() as tmp:
            p = Path(tmp)
            files = [VC / name for name in ("renderer_vulkan/vk_draw_pipe.h",
                     "renderer_vulkan/vk_rasterizer.cpp", "amdgpu/regs.h")]
            for f in files:
                (p/f).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(ROOT/f, p/f)
            for patch in sorted(PATCHES.glob("gow2018-*.patch"),
                            key=lambda p: 0 if p.stem == "gow2018-parallel" else int(p.stem.split("-r")[1])):
                subprocess.run(["git", "apply", *(["--recount"] if "parallel" in patch.name else []),
                                *["--include="+str(f) for f in files], patch],cwd=p,check=True)
            pipe, raster, regs = [(p/f).read_text() for f in files]
            post = raster[raster.index("void Rasterizer::PostDraw("):]
            code = r"""
#include <bits/stdc++.h>
#if defined(__linux__)
#include <linux/futex.h>
#include <sys/syscall.h>
#endif
using namespace std;
using u8=uint8_t;using u16=uint16_t;using u32=uint32_t;using u64=uint64_t;
#define ASSERT assert
#define COMMON_CPU_RELAX() atomic_signal_fence(memory_order_seq_cst)
namespace Common {
void SetCurrentThreadName(const char*){}
u64 FencedRDTSC(){return chrono::steady_clock::now().time_since_epoch().count();}
}
namespace Gow3Affinity{enum class Worker{DrawRec};void Apply(Worker){}}
namespace Gow3Threads{int Available(){return 8;}}
struct Regs{static constexpr u32 NumRegs=0xd000;array<u32,NumRegs> reg_array{};};
namespace AmdGpu {
""" + section(regs, "struct RegDirty {", "struct RegDelta {") + r"""
}
struct Model{Regs regs;};
constexpr u32 AlignPacket(u32 n){return (n+7)&~7u;}
u32 encode(u8* out,Model* liverpool,AmdGpu::RegDirty& dirty){
    auto start=out;
""" + section(post,"    // Count only active", "    const auto stages =") + section(
                post, "    auto* indices =", "    u32 stage_index =") + r"""
    return out-start;
}
""" + pipe[pipe.index("namespace Vulkan {"):] + r"""
struct Receiver {
    u64 seen=0;
    static void run(void* ctx,const u8* payload,u32 n){
        auto& r=*static_cast<Receiver*>(ctx);
        assert(Vulkan::DrawPipe::OnStageB());
        assert(n>=16&&n<=2064);
        assert(*reinterpret_cast<const u64*>(payload)==r.seen);
        assert(payload[n-1]==u8(r.seen));
        ++r.seen;
        if(r.seen%3000==0)this_thread::sleep_for(chrono::milliseconds(1));
    }
};
int main(){
    mt19937 rng(25);
    Model m;for(auto& v:m.regs.reg_array)v=rng();
    alignas(64) u8 data[240000];
    AmdGpu::RegDirty d;
    for(int trial=0;trial<3000;trial++){
        d.Clear();
        if(trial==1)d.Mark(0,Regs::NumRegs);
        if(trial>1)for(int j=0;j<trial%40;j++)d.Mark(rng()%Regs::NumRegs,1+rng()%96);
        vector<u16> ids;
        d.ForEachBlock([&](u32 block){ids.push_back(block);});
        auto n=encode(data,&m,d);
        assert(!d.active_words && !d.reset);
        for(auto mask:d.blocks)assert(mask==0);
        auto start=AlignPacket(ids.size()*sizeof(u16));
        constexpr auto words=AmdGpu::RegDirty::BlockWords;
        constexpr auto bytes=words*sizeof(u32);
        assert(n==start+bytes*ids.size());
        for(unsigned i=0;i<ids.size();i++){
            assert(reinterpret_cast<u16*>(data)[i]==ids[i]);
            assert(!memcmp(data+start+i*bytes,&m.regs.reg_array[words*ids[i]],bytes));
        }
    }
    Receiver receiver;
    Vulkan::DrawPipe q(Receiver::run,&receiver);
    for(u64 i=0;i<120000;i++){
        u32 n=16+rng()%2049;
        u8* p=q.Begin(n);memcpy(p,&i,8);p[n-1]=u8(i);
        q.Commit(n);
        if(i>=60000 && i%3000==2999){
            q.Drain();
            assert(q.Idle() && receiver.seen==i+1);
        }
        if(i>60000 && i%1753==0)q.Drain(42);
    }
    assert(q.packets==120000 && receiver.seen==120000);
}
"""
            (p/"ring.cpp").write_text(code)
            subprocess.run(["g++","-std=c++20","-O2","-pthread","ring.cpp","-o","ring"],cwd=p,check=True)
            subprocess.run(["./ring"],cwd=p,check=True,timeout=30)
