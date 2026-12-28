"""R130. Run the actual patched classifier and queue/timeline code on a host."""
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIONIC = ROOT / "tools/android/bionic"
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"


def execute(source):
    with tempfile.TemporaryDirectory() as tmp:
        exe = Path(tmp) / "test"
        sp.run([os.environ.get("CXX", "c++"), "-std=c++20", "-pthread", "-O2",
                "-x", "c++", "-", "-o", exe], input=source, text=True, check=True)
        sp.run([exe], check=True, timeout=10)


def overlay(tmp):
    patch = BIONIC / "gow2018-r130.patch"
    paths = re.findall(r"^\+\+\+ b/(gpu/.*)$", patch.read_text(), re.M)
    assert paths
    for rel in paths:
        (tmp / rel).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / rel, tmp / rel)
    for name in "parallel r54 r55 r56 r57 r59 r60 r61 r68 r82 r83 r84 r86 r92 r93 r122".split():
        old = BIONIC / f"gow2018-{name}.patch"
        flags = ["--recount"] if name == "parallel" else []
        include = ["--include=" + p for p in paths if "+++ b/" + p + "\n" in old.read_text()]
        if include:
            sp.run(["git", "apply", *flags, *include, old], cwd=tmp, check=True)
    sp.run(["git", "apply", patch], cwd=tmp, check=True)
    sp.run(["git", "apply", "-R", "--check", patch], cwd=tmp, check=True)


class R130(unittest.TestCase):
    def test_buffers(self):
        with tempfile.TemporaryDirectory() as tmp:
            overlay(Path(tmp))
            shader = Path(tmp) / "gpu/shadps4/shader_recompiler"
            info = (shader / "info.h").read_text()
            classify = info[info.index("inline u8 UniformCandidate131"):].split("\n} // namespace Shader")[0]
            spec = (shader / "specialization.h").read_text()
            self.assertEqual(spec.count("= UniformClass131("), 2)
            self.assertIn("uniform_buffer_size_log2 != other.buffers[i]", spec)
            vk = Path(tmp) / VK.relative_to(ROOT)
            cache = (vk / "vk_pipeline_serialization.cpp").read_text()
            for op in ("Read", "Write"):
                self.assertIn(f"sdata.{op}(uniform_buffer_masks.data()", cache)
            for name in ("vk_graphics_pipeline.cpp", "vk_rasterizer.cpp"):
                self.assertIn("uniform ? vk::DescriptorType::eUniformBuffer", (vk / name).read_text())
        execute(r"""
#include <cassert>
#include <initializer_list>
#include <cstdint>
using u8=uint8_t; using u32=uint32_t; using u64=uint64_t;
enum class SwStage {Vertex, Fragment, Compute};
struct Info { SwStage sw_stage=SwStage::Vertex; u64 pgm_hash=0; };
namespace IR { enum Type : unsigned {Void=0,U32=512,F32=4096}; }
bool True(unsigned x) {return x!=0;}
enum class BufferType { Guest, Other };
struct BufferResource { BufferType buffer_type=BufferType::Guest;
    bool is_written=false, is_formatted=false; unsigned used_types=IR::Type::U32; };
namespace AmdGpu { struct Buffer { u64 num_records=64,base_address=256; u32 stride=0; u32 GetStride()const{return stride;}
    explicit operator bool()const{return base_address!=0;}
    u64 GetSize()const{return num_records;} }; }
struct Profile {u32 uniform_buffer_level=2, uniform_buffer_slots=12,
    uniform_buffer_alignment=256, uniform_buffer_max_range=65536; bool uniform_adreno840=false;};
""" + classify + r"""
int main() {
    Info i; Profile p; BufferResource b; AmdGpu::Buffer s;
    auto test=[&](unsigned idx=0){return UniformBufferSizeLog2(p,i,b,s,idx);};
    for(s.num_records=0;s.num_records<=65537;++s.num_records)
        assert(test()==(!s.num_records||s.num_records>65536?0:s.num_records<=4096?12:16));
    s.num_records=0x40000001; s.stride=4; assert(!test());
    s={}; p.uniform_buffer_alignment=3; assert(!test()); p={};
    s.num_records=4096; p.uniform_buffer_max_range=16384; assert(test()==12);
    s.num_records=4097; assert(!test());
    s.num_records=4096;
    for (unsigned a : {4u,16u,64u,256u}) {
        p.uniform_buffer_alignment=a;
        for(unsigned off=0;off<256;++off){
            s.base_address=256+off;
            assert(test()==(off%a==0?12:0));
        }
    }
    s.base_address=256;
    p.uniform_buffer_alignment=1; assert(test()==12);
    p.uniform_buffer_alignment=512; assert(!test());
    p={}; s={}; assert(test(11)==12 && !test(12));
    p.uniform_buffer_level=0; assert(!test());
    p.uniform_buffer_level=1; assert(test()==12);
    i.sw_stage=SwStage::Fragment; assert(!test());
    p.uniform_buffer_level=2; b.used_types=4096; assert(test()==12);
    b.used_types|=512; assert(test()==12);
    b.used_types|=128; assert(!test());
    b.used_types=0; assert(!test());
    b={}; b.is_written=true; assert(!test());
    b={}; b.is_formatted=true; assert(!test());
    b={}; b.buffer_type=BufferType::Other; assert(!test());
    b={}; i.sw_stage=SwStage::Compute; assert(!test());
    i={}; i.pgm_hash=0xa78f6982; assert(!test());
    i.pgm_hash=0xc313f335; assert(!test());
    i.pgm_hash=0x43139654; assert(!test());
    i.pgm_hash=0x5f895df0; assert(!test());
    i.pgm_hash=0x02cd57bb; assert(test()==12);
    p.uniform_adreno840=true;
    assert(!test());
    i.pgm_hash=0xd81b9b00;
    assert(test(4)==12 && !test(5));
    s.num_records=4097; assert(!test(4));
    i.sw_stage=SwStage::Fragment; i.pgm_hash=0xd2a7adbc;
    assert(test()==16 && !test(1));
    s.num_records=4096; assert(!test());
    p={}; i={}; s.base_address=0; assert(!test());
}
""")

    def test_cache_selection(self):
        runner = (BIONIC / "run-bionic.sh").read_text()
        block = runner[runner.index('case "$(setting gow2018_ubo)"'):runner.index("export GOW3_PRESENT_SOCKET")]
        with tempfile.TemporaryDirectory() as tmp:
            def run(mode, action="game"):
                script = 'getprop(){ echo build; }\nsetting(){ echo "$mode"; }\n' + block
                return sp.check_output(["sh", "-eu", "-c", script + '\necho "$GOW3_UBO|$GOW3_GPU_USER_DIR"'],
                    env=dict(os.environ, files=tmp, mode=mode, turnip="system", level="0",
                             selection="720p", resolution="720p", action=action),
                    text=True).splitlines()[-1].split("|")
            keys = set()
            for mode in "012":
                value, key = run(mode)
                self.assertEqual(value, mode)
                self.assertEqual([value, key], run(mode, "precompile"))
                keys.add(key)
            self.assertEqual(len(keys), 3)
            self.assertEqual(run(""), run("2"))
            self.assertEqual(run("invalid"), run("2"))

    def test_timeline(self):
        cpp = (VK / "vk_semaphore.cpp").read_text()
        execute(r"""
#include <atomic>
#include <thread>
#include <cassert>
#include <initializer_list>
#include <cstdint>
#include <utility>
using u64=uint64_t;
#define ASSERT_MSG(...) ((void)0)
constexpr int WAIT_TIMEOUT=1;
namespace vk { enum class Result {eSuccess, eTimeout, eError};
struct SemaphoreWaitInfo {int semaphoreCount; int* pSemaphores; u64* pValues;}; }
using enum vk::Result;
struct Semaphore {
    std::atomic<u64> gpu_tick{0};
    bool IsFree(u64 t){return gpu_tick.load()>=t;}
    struct {int x; int operator*()const{return x;} int& get(){return x;}} semaphore;
    struct Device {
        int reads=0, waits=0; bool lost=false;
        Device& GetDevice(){return *this;}
        auto getSemaphoreCounterValue(int){++reads;return std::pair{eSuccess,2u};}
        auto waitSemaphores(const vk::SemaphoreWaitInfo*,int){
            ++waits; return lost?eError:waits==1?eTimeout:eSuccess;
        }
    } instance;
    void Refresh(); void Wait(u64);
};
""" + cpp[cpp.index("static void Publish130"):cpp.index("} // namespace Vulkan")] + r"""
int main(){
    Semaphore s; s.Wait(5); assert(s.gpu_tick==5 && s.instance.reads==1 && s.instance.waits==2);
    s.Wait(4); assert(s.instance.reads==1);
    s.instance.lost=true; s.Wait(9); assert(s.gpu_tick==5);
    std::thread a([&]{for(u64 i=0;i<10000;i++) Publish130(s.gpu_tick,i);});
    Publish130(s.gpu_tick,11000); a.join(); s.Refresh(); assert(s.gpu_tick==11000);
}
""")


if __name__ == "__main__":
    unittest.main()
