import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class Gow2018R69Tests(unittest.TestCase):
    def test_cpu_candidates_are_enabled_and_logged(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-2}"', launcher)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-4096}"', launcher)
        self.assertIn('prepWorkers=$GOW3_PREP_WORKERS', launcher)
        self.assertIn('CPU memory fault window: ${GOW3_FAULT_WINDOW} KiB', launcher)

    def test_expanded_vrs_pairs_remain_exact_and_guarded(self):
        patch = (ROOT / "tools/android/bionic/gow2018-r56.patch").read_text()
        added_pairs = re.findall(r"^\+\s*\(ps_hash == 0x[0-9a-f]+ && vs_hash == 0x[0-9a-f]+\)", patch, re.M)
        self.assertEqual(len(added_pairs), 116)  # 18 original pairs plus 98 candidates from the new workload
        self.assertIn('GOW2018_EXPAND56', patch)
        self.assertIn('key.num_color_attachments == 5', patch)
        self.assertIn('vk::Format::eD32SfloatS8Uint', patch)

    def test_offline_precompile_stays_separate_from_game_launch(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PRECOMPILE_ONLY=1', launcher)
        self.assertIn('offline pipeline compilation: saved pipelines only; guest eboot will not run', launcher)


if __name__ == "__main__":
    unittest.main()
