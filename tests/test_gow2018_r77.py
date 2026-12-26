"""Validate register dirty-mask enumeration and checksum gating without game data."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GPU = ROOT / "gpu/shadps4/video_core"

class RegisterWorkCut(unittest.TestCase):
    def test_actual_dirty_mask_and_delta_are_equivalent(self):
        compiler = shutil.which("g++")
        if not compiler:
            self.skipTest("requires C++20 compiler")
        code = (GPU / "amdgpu/regs.h").read_text()
        # Compile the production structs, with only the unrelated hardware register
        # declarations replaced by a same-size register array.
        begin = code.index("struct RegDirty {")
        end = code.index("#undef DO_CONCAT2", begin)
        stub = """#include <array>
#include <bit>
#include <algorithm>
#include <cstring>
#include <cstdint>
#include <vector>
using u32=uint32_t; using u16=uint16_t; using u8=uint8_t; using u64=uint64_t;
struct Regs { static constexpr u32 NumRegs=0xd000; std::array<u32,NumRegs> reg_array{}; void SetDefaults(){reg_array.fill(0x12345678);} };
"""
        fixture = r"""
#include <bitset>
#include <cassert>
#include <random>
int main() {
    std::mt19937 gen(12345);
    Regs src{}, dst{};
    RegDirty dirty;
    std::bitset<RegDirty::NumBlocks> expected;
    for (unsigned frame=0; frame<20000; ++frame) {
        if (frame%17==0) {
            src.SetDefaults(); dirty.Clear(); dirty.reset=true; expected.reset();
        }
        for (unsigned j=0; j<1+frame%47; ++j) {
            u32 at=gen()%Regs::NumRegs, n=gen()%99;
            dirty.Mark(at,n);
            for (u32 i=at;i<std::min(Regs::NumRegs,at+n);++i) {
                expected.set(i/RegDirty::BlockWords); src.reg_array[i]=gen();
            }
        }
        std::vector<u32> got, want;
        dirty.ForEachBlock([&](u32 b){ got.push_back(b); });
        for (u32 i=0;i<expected.size();++i) if(expected.test(i)) want.push_back(i);
        assert(got==want);
        RegDelta delta;
        delta.Capture(src,dirty); delta.Apply(dst);
        assert(src.reg_array==dst.reg_array);
        dirty.Clear(); expected.reset();
        assert(!dirty.reset);
        dirty.ForEachBlock([](auto){assert(false);});
    }
    // Exercise mask boundaries, full words and counts larger than the register file.
    for (u32 at=0; at<Regs::NumRegs; at+=127) {
        for (u32 length : {1u,32u,2047u,2048u,2049u,8193u,~0u}) {
            dirty.Mark(at,length);
            u32 next=at/RegDirty::BlockWords;
            dirty.ForEachBlock([&](u32 b){assert(b==next++);});
            const u32 end=at+std::min(length,Regs::NumRegs-at);
            assert(next==(end+RegDirty::BlockWords-1)/RegDirty::BlockWords);
            dirty.Clear();
            assert(!dirty.active_words);
            for (auto mask : dirty.blocks) assert(!mask);
        }
    }
    dirty.Mark(0,Regs::NumRegs);
    unsigned n=0;
    dirty.ForEachBlock([&](u32 b){assert(b==n++);});
    assert(n==RegDirty::NumBlocks);
    dirty.Clear();
    dirty.Mark(Regs::NumRegs,1);
    dirty.Mark(0,0);
    dirty.ForEachBlock([](auto){assert(false);});
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "registers.cpp"
            exe = Path(tmp) / "registers"
            src.write_text(stub + code[begin:end] + fixture)
            subprocess.run([compiler, "-std=c++20", "-O2", str(src), "-o", str(exe)], check=True)
            subprocess.run([str(exe)], check=True)

    def test_checksum_guard_is_global_for_nested_indirect_buffers(self):
        cpp = (GPU / "amdgpu/liverpool.cpp").read_text()
        h = (GPU / "amdgpu/liverpool.h").read_text()
        self.assertIn("bool update_checksum = true", h)
        self.assertIn("const bool update_checksum = rasterizer && rasterizer->GetDrawPreparation().Enabled();", cpp)
        self.assertIn("gfx_reg_checksum, &pipe_dirty, update_checksum", cpp)
        self.assertIn("if (update_checksum) {", cpp)
        self.assertNotIn("register_state_counter_batch", cpp)
        self.assertNotIn("std::memcmp(dst, payload", cpp)
        rasterizer = (GPU / "renderer_vulkan/vk_rasterizer.cpp").read_text()
        self.assertIn("dirty.ForEachBlock", rasterizer)
        self.assertNotIn("dirty.blocks.test(block)", rasterizer)

if __name__ == "__main__":
    unittest.main()
