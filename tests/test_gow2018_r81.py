"""Compile production R81 paths with test doubles, no game binaries."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
PATCH = (ROOT / "tools/android/bionic/gow2018-r81.patch").read_text()
ADDED = "\n".join(line[1:] for line in PATCH.splitlines() if line.startswith("+"))


@unittest.skipUnless(shutil.which("g++"), "requires C++20")
class R81(unittest.TestCase):
    def check(self, body):
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp) / "check"
            source = """#include <cassert>
#include <chrono>
#include <atomic>
#include <cstring>
#include <cstdint>
using u32=uint32_t;
using u64=uint64_t;
using VAddr=u64;
""" + body
            subprocess.run(["g++","-std=c++20","-O2","-x","c++","-","-o",exe],
                           input=source,text=True,check=True)
            subprocess.run([exe],check=True,timeout=10)

    def test_hdr_identity_and_lifetime(self):
        start = ADDED.index("struct HdrSubmission")
        end = ADDED.index("} submitted;", start) + len("} submitted;")
        begin = ADDED.index("void BufferCache::SubmitHdrOutput()")
        stop = ADDED.index("\n}",begin)+2
        self.check("""
struct Buffer { bool IsInBounds(u64 at,u64 n) const {return at==1024 && n==16;} };
namespace Gow3Stats { std::atomic<u64> gpu_frames{6}; }
namespace GowGraphicsLog { std::atomic<unsigned> hdrEarlyIssued{}; }
namespace Vulkan { struct DrawPipe {static bool OnStageB(){return true;}}; }
struct Early {
    static constexpr u64 Window=512*1024;
    bool hdr_bound=true,hdr_enabled=true,hdr_tagged=true;
    u64 hdr_addr=1024, previous_addr=1024,previous_epoch=10,previous_frame=5,
        hdr_offset=Window,hdr_budget=12,last_early_frame=0,previous_tick=19;
    Buffer *previous_arena{};
    struct {u64 token(u64) {return 10;}} hdr55;
""" + ADDED[start:end] + """
};
struct BufferCache {
    Early data, *early=&data;
    static constexpr u32 arena_page_bits=30;
    Buffer arena, *address_space[1]={&arena};
    struct { unsigned flushes=0;bool InRenderingScope(){return false;}
        u64 CurrentTick(){return 23;}void Flush(){++flushes;}} scheduler;
    void RecordHdrCopy(const Buffer* b,u64 addr,u64 slot){
        assert(b==&arena && addr==1024 && slot==0);
    }
    void SubmitHdrOutput();
};
""" + ADDED[begin:stop] + """
int main(){
    BufferCache bc;
    auto& h=bc.data;
    h.previous_arena=&bc.arena;
    bc.SubmitHdrOutput();
    assert(bc.scheduler.flushes==1 && h.hdr_budget==11 && h.previous_tick==19);
    auto& s=h.submitted;
    assert(s.Matches(&bc.arena,1024,10,6,0));
    assert(!s.Matches(nullptr,1024,10,6,0));
    assert(!s.Matches(&bc.arena,1025,10,6,0));
    assert(!s.Matches(&bc.arena,1024,11,6,0));
    assert(!s.Matches(&bc.arena,1024,10,7,0));
    assert(!s.Matches(&bc.arena,1024,10,6,Early::Window));
    h.hdr_bound=true;bc.SubmitHdrOutput();assert(bc.scheduler.flushes==1);
    for(u64 addr=990;addr<1080;++addr)for(u64 bytes=0;bytes<48;++bytes){
        s.valid=true;
        s.InvalidateWrite(addr,bytes);
        assert(s.valid==!(bytes && addr<1040 && addr+bytes>1024));
    }
    s.valid=true;s.InvalidateWrite(0,UINT64_MAX);assert(!s.valid);
    h.last_early_frame=0;h.hdr_bound=true;h.hdr_budget=0;
    bc.SubmitHdrOutput();assert(bc.scheduler.flushes==1);
}
""")
        self.assertIn("if (!early_match) scheduler.Flush();", ADDED)
        self.assertIn("eTransferWrite", ADDED)
        self.assertIn("eHostRead", ADDED)

    def test_graphics_sh_writes(self):
        cpp = (ROOT/"gpu/shadps4/video_core/amdgpu/liverpool.cpp").read_text()
        a = cpp.index("static inline bool WriteGraphicsSh")
        b = cpp.index("void Liverpool::ApplyGraphicsRegisterPacket",a)
        self.check("""
struct Regs{static constexpr u32 ShRegWordOffset=0x2c00; u32 reg_array[0xd000]{};};
struct PM4Header{u32 v;};
struct PM4CmdSetData{u32 v, reg_offset;};
struct ComputeProgram{u32 words[64];};
struct RegDirty{u32 at=0,n=0;void Mark(u32 a,u32 count){at=a;n=count;}};
""" + cpp[a:b] + """
int main(){
    Regs r{};
    for(u32 offset=0;offset<1024;++offset)for(u32 n=0;n<=32;++n){
        u32 packet[34]{0,offset};
        for(u32 j=0;j<n;j++)packet[j+2]=offset*32+j+1;
        RegDirty d{};
        auto header=reinterpret_cast<const PM4Header*>(packet);
        const bool gfx=WriteGraphicsSh(r,header,n+1,&d);
        assert(gfx==(offset<512 || offset>576));
        if(gfx){
            assert(d.n==n && d.at==Regs::ShRegWordOffset+offset);
            assert(!std::memcmp(r.reg_array+d.at,packet+2,n*4));
            assert(WriteGraphicsSh(r,header,n+1,nullptr));
        }else assert(!d.n && !d.at);
    }
}
""")
        self.assertIn("opcode == PM4ItOpcode::SetShReg && !update_checksum", cpp)
