"""Verify the exact R59 descriptor equality policy extracted from the patch."""
import pathlib, subprocess, tempfile, unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]

class R59(unittest.TestCase):
    def test_descriptor_equivalence(self):
        patch=(ROOT/'tools/android/bionic/gow2018-r59.patch').read_text()
        marker="+++ b/gpu/shadps4/video_core/renderer_vulkan/gow59_desc.h\n"
        body=patch.split(marker,1)[1].split("\n--- ",1)[0]
        header="\n".join(x[1:] for x in body.splitlines() if x.startswith("+"))+"\n"
        with tempfile.TemporaryDirectory() as tmp:
            d=pathlib.Path(tmp);(d/'gow59_desc.h').write_text(header)
            exe=d/'test'
            subprocess.run(['g++','-std=c++20','-O2','-fsanitize=undefined','-I',tmp,str(ROOT/'tests/gow2018_desc59.cpp'),'-o',str(exe)],check=True)
            subprocess.run([str(exe)],check=True)
