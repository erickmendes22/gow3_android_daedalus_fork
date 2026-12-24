import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class Gow2018R70Tests(unittest.TestCase):
    def test_apk_version_matches_r70_validator(self):
        gradle = (ROOT / "android-launcher/app/build.gradle.kts").read_text()
        self.assertIn("versionCode = 2016127", gradle)
        self.assertIn('versionName = "0.1.0-r70-bionic"', gradle)

    def test_cpu_candidates_are_enabled_and_logged(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-2}"', launcher)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-4096}"', launcher)
        self.assertIn('prepWorkers=$GOW3_PREP_WORKERS', launcher)
        self.assertIn('CPU memory fault window: ${GOW3_FAULT_WINDOW} KiB', launcher)
        self.assertIn('GOW3_THREAD_TRACE="${GOW3_THREAD_TRACE:-1}"', launcher)
        trace = (ROOT / "gpu/shadps4/core/libraries/videoout/gow3_thread_trace.h").read_text()
        self.assertIn("interval=250ms", trace)
        self.assertIn("CLOCK_THREAD_CPUTIME_ID", trace)
        self.assertIn("last-processor sample counts", trace)

    def test_vrs_list_stays_at_the_pre_r69_safe_baseline(self):
        patch = (ROOT / "tools/android/bionic/gow2018-r56.patch").read_text()
        added_pairs = re.findall(r"^\+\s*\(ps_hash == 0x[0-9a-f]+ && vs_hash == 0x[0-9a-f]+\)", patch, re.M)
        self.assertEqual(len(added_pairs), 18)
        self.assertIn('GOW2018_EXPAND56', patch)
        self.assertIn('key.num_color_attachments == 5', patch)
        self.assertIn('vk::Format::eD32SfloatS8Uint', patch)

    def test_offline_precompile_stays_separate_from_game_launch(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PRECOMPILE_ONLY=1', launcher)
        self.assertIn('offline pipeline compilation: saved pipelines only; guest eboot will not run', launcher)


if __name__ == "__main__":
    unittest.main()
