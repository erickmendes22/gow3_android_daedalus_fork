"""Validate the exact optimizer shipped in the native patch."""
import pathlib
import tempfile
import subprocess
import shutil
import unittest

class ShaderFields(unittest.TestCase):
    def test_fields(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        patch = (root / "tools/android/bionic/gow2018-parallel.patch").read_text()
        header = patch.split("+++ b/gpu/shadps4/video_core/renderer_vulkan/gow47_spv.h\n")[1].split("diff --git")[0]
        with tempfile.TemporaryDirectory() as d:
            path=pathlib.Path(d)
            (path/"gow47_spv.h").write_text("".join(l[1:] for l in header.splitlines(True) if l.startswith("+")))
            (path/"test.cpp").write_text(r"""
#include "gow47_spv.h"
#include <cassert>
using namespace Vulkan::Gow47;
int main(){
    std::vector<Word> code={
     0x07230203,0x10000,0,130,0, (2<<16)|17,1, (3<<16)|14,0,1,
     (5<<16)|15,5,10,0x6e69616d,0,(6<<16)|16,10,17,1,1,1,
     (2<<16)|19,1,(3<<16)|33,2,1,(4<<16)|21,101,32,0,
     (4<<16)|43,101,110,0xabcdefu,(4<<16)|43,101,111,10,
     (4<<16)|43,101,112,8,(4<<16)|43,101,113,255,
     (5<<16)|54,1,10,0,2,(2<<16)|248,11,
     (5<<16)|194,101,115,110,111,(5<<16)|199,101,116,115,113,
     (1<<16)|253,(1<<16)|56};
    for (const auto* name: {"before.spv","after.spv"}) {
        auto *f=fopen(name,"wb");assert(f);
        assert(fwrite(code.data(),4,code.size(),f)==code.size());fclose(f);
        assert(Fold(code)==(name[0]=='b'?1u:0u));
    }
}
""")
            subprocess.run(["g++","-std=c++20","-O2","-Wall","-Werror","test.cpp","-o","test"],cwd=d,check=True)
            subprocess.run(["./test"],cwd=d,check=True)
            validator=shutil.which("spirv-val")
            if validator:
                for shader in ("before.spv","after.spv"):
                    subprocess.run([validator,"--target-env","vulkan1.1",shader],cwd=d,check=True)

    def test_export_option_is_removed_from_launcher_runner(self):
        root = pathlib.Path(__file__).resolve().parents[1]
        src = (root / "tools/android/bionic/run-bionic.sh").read_text()
        section = src[src.index("unset GOW2018_SPV_DIR"):src.index("export GOW2018_CAPTURE_DIR=")]
        self.assertNotIn("setting gow2018_spv_export", section)
        self.assertNotIn("export GOW2018_SPV_DIR=", section)
        script = 'set -eu\nsetting() { echo "$pref"; }\n' + section
        with tempfile.TemporaryDirectory() as d:
            marker = pathlib.Path(d) / "diagnostics/r49-shaders/include"
            for mode,pref in [("game",""),("game","1"),("game","0"),("game","1"),("vulkan","1")]:
                subprocess.run(["sh","-c",script,"test",mode],check=True,env={"files":d,"pref":pref})
                self.assertFalse(marker.exists())
