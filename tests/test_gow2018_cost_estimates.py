"""Synthetic CPU models; no per-frame or on-device gain is implied."""
import math
from pathlib import Path
import unittest


def fault_window_saved_ms(protect_ms: float, observed_calls: int, touched_pages: int,
                          current_pages_per_window: int,
                          candidate_pages_per_window: int,
                          credited_fraction: float = 0.25) -> tuple[float, int, int]:
    current_calls = math.ceil(touched_pages / current_pages_per_window)
    projected_calls = math.ceil(touched_pages / candidate_pages_per_window)
    avoided = max(0, current_calls - projected_calls)
    saved = protect_ms * credited_fraction * avoided / observed_calls
    return saved, projected_calls, avoided


class SyntheticCriticalCostEstimates(unittest.TestCase):
    def test_historical_1m_to_4m_model_is_not_an_increment_over_r70(self):
        historical, _, _ = fault_window_saved_ms(16.0, 64, 16_384, 256, 1024)
        r70_to_r71, projected_calls, avoided = fault_window_saved_ms(
            16.0, 64, 16_384, 1024, 1024)
        self.assertAlmostEqual(historical, 3.0, places=3)
        self.assertEqual(projected_calls, 16)
        self.assertEqual(avoided, 0)
        self.assertEqual(r70_to_r71, 0.0)

    def test_r70_fault_window_and_worker_policy_are_preserved(self):
        root = Path(__file__).resolve().parents[1]
        runtime_patch = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("env ? std::strtoull(env, nullptr, 10) : 4096", runtime_patch)
        self.assertIn("std::clamp<u64>(kib, 4, 4096)", runtime_patch)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-4096}"', launcher)
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-2}"', launcher)

    def test_offline_precompile_is_serial_and_does_not_restore_driver_cache(self):
        root = Path(__file__).resolve().parents[1]
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("GOW3_PARALLEL_WARMUP=0 GOW3_PIPELINE_BINARIES=0", launcher)
        self.assertIn("GOW3_GPU_COMPILER_WORKERS=1 GOW3_DRIVER_CACHE=1 GOW3_PIPELINE_CACHE=1", launcher)
        self.assertIn("GOW3_DRIVER_CACHE_LOAD=0", launcher)
        cache = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        self.assertIn("GOW3_DRIVER_CACHE_LOAD", cache)
        self.assertIn("saving remains enabled", cache)

    def test_offline_precompile_stays_in_launcher(self):
        root = Path(__file__).resolve().parents[1]
        main = (root / "android-launcher/app/src/main/java/com/gow3/android/MainActivity.kt").read_text()
        launcher = (root / "android-launcher/app/src/main/java/com/gow3/android/ui/LauncherScreen.kt").read_text()
        self.assertIn("startOfflinePipelineCompilation()", main)
        self.assertNotIn('.putExtra("action", "precompile")', main)
        self.assertIn("SurfaceView(context)", launcher)

    def test_gpu_savings_are_not_projected_without_a_matched_capture(self):
        root = Path(__file__).resolve().parents[1]
        archive = (root / "android-launcher/app/src/main/java/com/gow3/android/data/LogArchive.kt").read_text()
        self.assertIn("GPU savings vs baseline | not estimated", archive)
        self.assertNotIn("720p->540p", archive)


if __name__ == "__main__":
    unittest.main()
