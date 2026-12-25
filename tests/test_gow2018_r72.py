import re
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]


class Gow2018R72RegressionRollbackTests(unittest.TestCase):
    def test_apk_version_matches_r75_validator(self):
        gradle = (ROOT / "android-launcher/app/build.gradle.kts").read_text()
        self.assertIn("versionCode = 2016132", gradle)
        self.assertIn('versionName = "0.1.0-r75-bionic"', gradle)

    def test_cpu_candidates_are_logged_without_enabling_unvalidated_workers(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-0}"', launcher)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-1024}"', launcher)
        self.assertIn('renderer=R75', launcher)
        self.assertIn('selective_vrs55=$(setting gow2018_selective_vrs55)', launcher)
        self.assertIn('GOW3_PIPE_SPIN_US="${GOW3_PIPE_SPIN_US:-5}"', launcher)
        self.assertIn('pipeSpin=${GOW3_PIPE_SPIN_US}us', launcher)
        self.assertIn('prepWorkers=$GOW3_PREP_WORKERS', launcher)
        self.assertIn('CPU memory fault window: ${GOW3_FAULT_WINDOW} KiB', launcher)
        self.assertIn('GOW3_THREAD_TRACE="${GOW3_THREAD_TRACE:-1}"', launcher)
        trace = (ROOT / "gpu/shadps4/core/libraries/videoout/gow3_thread_trace.h").read_text()
        self.assertIn("interval=250ms", trace)
        self.assertIn("CLOCK_THREAD_CPUTIME_ID", trace)
        self.assertIn("last-processor sample counts", trace)

    def test_r68_shader_cache_schema_is_used_for_gameplay(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertNotIn("export GOW2018_SHADER_TABLES=1", launcher)
        self.assertEqual(launcher.count("export GOW2018_SHADER_TABLES=0"), 1)
        self.assertIn("GOW3_DRIVER_CACHE_LOAD=0", launcher)

    def test_r68_expanded_pair_set_is_exact_and_gated_by_selective_vrs(self):
        patch56 = (ROOT / "tools/android/bionic/gow2018-r56.patch").read_text()
        patch57 = (ROOT / "tools/android/bionic/gow2018-r57.patch").read_text()
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        added = "\n".join(line for line in patch56.splitlines() if line.startswith("+"))
        candidates = set(re.findall(r"ps_hash == 0x([0-9a-f]+) && vs_hash == 0x([0-9a-f]+)", added))
        self.assertEqual(len(candidates), 18)
        exclusions = {
            ("ac0cf907", "5f895df0"), ("d9b13d6c", "2213b4ba"),
            ("a9edd531", "a5dbcb6d"), ("a9edd531", "8478bf93"),
        }
        active_r68 = {
            ("1001f50a", "cc6f5cb7"), ("3fc2e8e7", "8478bf93"),
            ("5cadb8bf", "682fe85e"), ("7141ab56", "2213b4ba"),
            ("74ee7cd0", "682fe85e"), ("9ba4b2a3", "eb1b83a0"),
            ("a8f70e3b", "5f895df0"), ("a9edd531", "682fe85e"),
            ("b8657b56", "5f895df0"), ("bd0dd279", "5f895df0"),
            ("c8c22d99", "3fe585d4"), ("f03d9e45", "3fe585d4"),
            ("f4fcbb5a", "5f895df0"), ("ffa1cb1e", "5f895df0"),
        }
        self.assertEqual(candidates - exclusions, active_r68)
        self.assertIn("const bool tiny57", patch57)
        self.assertIn("GOW2018_SELECTIVE_VRS55=1 GOW2018_EXPAND56=1", launcher)
        self.assertIn("(selected_pair || extra56) && key.num_color_attachments == 5", patch56)
        self.assertIn("vk::Format::eD32SfloatS8Uint", patch56)

    def test_core6_draw_path_uses_sparse_dirty_blocks_and_skips_unused_hash(self):
        regs = (ROOT / "gpu/shadps4/video_core/amdgpu/regs.h").read_text()
        liverpool = (ROOT / "gpu/shadps4/video_core/amdgpu/liverpool.cpp").read_text()
        rasterizer = (ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.cpp").read_text()
        driver = (ROOT / "gpu/shadps4/core/libraries/videoout/driver.cpp").read_text()
        self.assertIn("dirty_block_indices", regs)
        self.assertIn("DirtyBlocks() const", regs)
        self.assertIn("blocks.reset(dirty_block_indices[i])", regs)
        self.assertIn("std::memcmp(dst, payload", liverpool)
        self.assertIn("draw_prep && draw_prep->Enabled()", liverpool)
        self.assertIn("dirty.DirtyBlocks()", rasterizer)
        self.assertIn("dirty_blocks=sparse", driver)
        self.assertNotIn("dirty.blocks.test(block)", rasterizer)

    def test_synthetic_cpu_gate_runs_with_r74_draw_loads(self):
        workflow = (ROOT / ".github/workflows/bionic-apk.yml").read_text()
        self.assertIn("tests/gow2018_cpu_joint_bench.cpp", workflow)
        self.assertIn('cpu-draw-bench" 1257 0 0 60 1 2', workflow)
        self.assertIn('cpu-draw-bench" 1797 0 0 60 1 2', workflow)
        self.assertIn('cpu-draw-bench" 2490 0 0 30 1 2', workflow)

    def test_offline_precompile_stays_separate_from_game_launch(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_PRECOMPILE_ONLY=1', launcher)
        self.assertIn('offline pipeline compilation: saved pipelines only; guest eboot will not run', launcher)


if __name__ == "__main__":
    unittest.main()
