"""Synthetic source-level checks for GOW2018 R70; no captured measurements."""
import math
from pathlib import Path
import re
import unittest


def fault_window_saved_ms(protect_ms: float, observed_calls: int, touched_pages: int,
                          current_pages_per_window: int = 256,
                          candidate_pages_per_window: int = 1024,
                          credited_fraction: float = 0.25) -> tuple[float, int, int]:
    """Project only the sequential share of a synthetic 4 KiB page stream."""
    current_calls = math.ceil(touched_pages / current_pages_per_window)
    projected_calls = math.ceil(touched_pages / candidate_pages_per_window)
    avoided = max(0, current_calls - projected_calls)
    saved = protect_ms * credited_fraction * avoided / observed_calls
    return saved, projected_calls, avoided


class SyntheticCriticalCostEstimates(unittest.TestCase):
    def test_window_model_is_monotonic_for_synthetic_pages(self):
        small, small_calls, _ = fault_window_saved_ms(
            8.0, 32, 4096, candidate_pages_per_window=256)
        large, large_calls, _ = fault_window_saved_ms(
            8.0, 32, 4096, candidate_pages_per_window=1024)
        self.assertGreater(large, small)
        self.assertLess(large_calls, small_calls)

    def test_4m_window_is_not_silently_capped_in_runtime(self):
        root = Path(__file__).resolve().parents[1]
        runtime_patch = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("env ? std::strtoull(env, nullptr, 10) : 4096", runtime_patch)
        self.assertIn("std::clamp<u64>(kib, 4, 4096)", runtime_patch)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-4096}"', launcher)

    def test_two_draw_prep_workers_are_requested_and_bounded(self):
        root = Path(__file__).resolve().parents[1]
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        source = (root / "gpu/shadps4/video_core/renderer_vulkan/vk_draw_prep.cpp").read_text()
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-2}"', launcher)
        self.assertIn('std::clamp(std::atoi(env), 0, 16)', source)

    def test_safe_pre_r69_pairs_keep_exact_mrt5_guard_and_exclusions(self):
        root = Path(__file__).resolve().parents[1]
        patch = (root / "tools/android/bionic/gow2018-r56.patch").read_text()
        self.assertIn("(selected_pair || extra56) && key.num_color_attachments == 5", patch)
        self.assertIn("pipeline_rendering_ci.depthAttachmentFormat == vk::Format::eD32SfloatS8Uint", patch)
        added = "\n".join(line for line in patch.splitlines() if line.startswith("+"))
        pairs = set(re.findall(r"ps_hash == 0x([0-9a-f]+) && vs_hash == 0x([0-9a-f]+)", added))
        self.assertEqual(len(pairs), 18)
        excluded = set("d4eee789 c34f87d7 3b5bb927 ad7f16ea f50915d7 9775f639 "
                       "c313f335 aeb06794 e0e41f5d 22304504 4d59bde3 f2da155f".split())
        self.assertTrue(excluded.isdisjoint(ps for ps, _ in pairs))

    def test_offline_precompile_is_serial_and_does_not_restore_driver_cache(self):
        root = Path(__file__).resolve().parents[1]
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0", launcher)
        self.assertIn("GOW3_GPU_COMPILER_WORKERS=1 GOW3_DRIVER_CACHE=1 GOW3_PIPELINE_CACHE=1", launcher)
        self.assertIn("GOW3_DRIVER_CACHE_LOAD=0", launcher)
        cache = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        self.assertIn("GOW3_DRIVER_CACHE_LOAD", cache)
        self.assertIn("saving remains enabled", cache)

    def test_offline_precompile_stays_separate_from_game_launch(self):
        root = Path(__file__).resolve().parents[1]
        main = (root / "android-launcher/app/src/main/java/com/gow3/android/MainActivity.kt").read_text()
        launcher = (root / "android-launcher/app/src/main/java/com/gow3/android/ui/LauncherScreen.kt").read_text()
        self.assertIn("startOfflinePipelineCompilation()", main)
        self.assertNotIn('.putExtra("action", "precompile")', main)
        self.assertIn("SurfaceView(context)", launcher)

    def test_gpu_savings_are_not_projected_from_a_resolution_change(self):
        root = Path(__file__).resolve().parents[1]
        archive = (root / "android-launcher/app/src/main/java/com/gow3/android/data/LogArchive.kt").read_text()
        self.assertIn("GPU savings vs baseline | not estimated", archive)
        self.assertNotIn("720p->540p", archive)


if __name__ == "__main__":
    unittest.main()
