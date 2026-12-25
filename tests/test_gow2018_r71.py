import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


class Gow2018R72Tests(unittest.TestCase):
    def test_r74_uses_r62_turnip_and_new_identity(self):
        gradle = (ROOT / "android-launcher/app/build.gradle.kts").read_text()
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        driver = json.loads((ROOT / "tools/android/bionic/driver.json").read_text())
        self.assertIn("versionCode = 2016131", gradle)
        self.assertIn('versionName = "0.1.0-r74-bionic"', gradle)
        self.assertIn("renderer=R74", launcher)
        self.assertIn('GOW3_PIPE_SPIN_US="${GOW3_PIPE_SPIN_US:-5}"', launcher)
        self.assertEqual(driver["id"], "turnip-v41-gow2018-r62")
        self.assertEqual(driver["archive_sha256"],
                         "1f5dde9d7388c5c36c1dea3897034ca51d7167e19befcc0831b0fb272a4bd365")

    def test_cpu_defaults_and_thread_logging_are_explicit(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        trace = (ROOT / "gpu/shadps4/core/libraries/videoout/gow3_thread_trace.h").read_text()
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-0}"', launcher)
        self.assertIn('GOW61_TRACE="${GOW61_TRACE:-0}"', launcher)
        self.assertIn('GOW61 CPU counters: trace=$GOW61_TRACE', launcher)
        self.assertIn('export GOW2018_SHADER_TABLES=0', launcher)
        self.assertEqual(launcher.count('export GOW2018_SHADER_TABLES=0'), 1)
        r59 = (ROOT / "tools/android/bionic/gow2018-r59.patch").read_text()
        self.assertNotIn('GOW3_DESC_DEDUP', r59)
        r61 = (ROOT / "tools/android/bionic/gow2018-r61.patch").read_text()
        self.assertIn('std::getenv("GOW61_TRACE")', r61)
        self.assertIn('if(trace61 && !IsCompute())', r61)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-1024}"', launcher)
        self.assertIn("interval=250ms", trace)
        self.assertIn("last-processor sample counts", trace)
        self.assertIn("prepWorkers=$GOW3_PREP_WORKERS", launcher)

    def test_vrs_stays_at_the_r68_safe_pair_set(self):
        patch = (ROOT / "tools/android/bionic/gow2018-r56.patch").read_text()
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        pairs = re.findall(
            r"^\+\s*\(ps_hash == 0x[0-9a-f]+ && vs_hash == 0x[0-9a-f]+\)",
            patch, re.M)
        self.assertEqual(len(pairs), 18)
        self.assertIn("(selected_pair || extra56) && key.num_color_attachments == 5", patch)
        self.assertIn("vk::Format::eD32SfloatS8Uint", patch)
        self.assertNotIn("R69", patch)
        self.assertIn("GOW2018_SELECTIVE_VRS55=1 GOW2018_EXPAND56=1", launcher)

    def test_workflow_compiles_thread_trace_test_and_uses_r62(self):
        workflow = (ROOT / ".github/workflows/bionic-apk.yml").read_text()
        self.assertIn("Turnip-V41-GOW2018-R62.zip", workflow)
        self.assertIn("tests/gow2018_thread_trace.cpp", workflow)
        self.assertIn("tests/gow2018_shader_info_cache_bench.cpp", workflow)
        self.assertNotIn("R63.zip", workflow)


if __name__ == "__main__":
    unittest.main()
