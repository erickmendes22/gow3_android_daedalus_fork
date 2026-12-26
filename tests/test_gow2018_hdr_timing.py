"""Test HDR timing counters from the Android patch without a device or game data."""
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class HdrTimingTest(unittest.TestCase):
    @unittest.skipUnless(shutil.which("g++"), "requires a C++ compiler")
    def test_ready_and_waited_are_separate_and_reset(self):
        patch = (ROOT / "tools/android/bionic/gow2018-r54.patch").read_text()
        additions = "\n".join(line[1:] for line in patch.splitlines() if line.startswith("+"))
        begin = additions.index("struct HdrTiming {")
        end = additions.index("hdr_timing[2]{};") + len("hdr_timing[2]{};")
        report = additions.index("    for (unsigned waited = 0;", end)
        stop = additions.index("\n    }", report) + len("\n    }")
        source = "#include <atomic>\n#include <cstdio>\n" + additions[begin:end]
        source += "\nvoid report(unsigned n) {\n" + additions[report:stop] + "\n}\n"
        source += """
int main() {
    hdr_timing[0].Add(12, 3, 0);
    hdr_timing[1].Add(4, 2, 9);
    hdr_timing[1].Add(7, 6, 8);
    report(0);
    report(1);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "timing"
            subprocess.run(["g++", "-std=c++20", "-x", "c++", "-", "-o", exe],
                           text=True, input=source, check=True)
            log = subprocess.run([exe], capture_output=True, text=True, check=True).stderr
        self.assertIn("id=0 waited=0 n=1 gapUs=12 flushUs=3 waitUs=0", log)
        self.assertIn("id=0 waited=1 n=2 gapUs=11 flushUs=8 waitUs=17", log)
        self.assertEqual(log.count("n=0 gapUs=0 flushUs=0 waitUs=0"), 2)
