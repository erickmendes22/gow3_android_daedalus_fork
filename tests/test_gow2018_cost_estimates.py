"""Synthetic CPU fault-window checks for GOW2018 R71."""
import math
from pathlib import Path
import unittest


def fault_window_saved_ms(protect_ms: float, observed_calls: int, touched_pages: int,
                          current_pages_per_window: int = 256,
                          candidate_pages_per_window: int = 1024,
                          credited_fraction: float = 0.25) -> tuple[float, int, int]:
    """Project a bounded contiguous 4 KiB page stream with conservative credit."""
    current_calls = math.ceil(touched_pages / current_pages_per_window)
    projected_calls = math.ceil(touched_pages / candidate_pages_per_window)
    avoided = max(0, current_calls - projected_calls)
    saved = protect_ms * credited_fraction * avoided / observed_calls
    return saved, projected_calls, avoided


class SyntheticCriticalCostEstimates(unittest.TestCase):
    def test_4m_window_exceeds_one_ms_on_synthetic_stream(self):
        saved, projected_calls, avoided = fault_window_saved_ms(
            16.0, 64, 16_384)
        self.assertEqual(projected_calls, 16)
        self.assertEqual(avoided, 48)
        self.assertAlmostEqual(saved, 3.0, places=3)
        self.assertGreater(saved, 1.0)

    def test_4m_window_is_default_and_workers_stay_off(self):
        root = Path(__file__).resolve().parents[1]
        runtime_patch = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("env ? std::strtoull(env, nullptr, 10) : 4096", runtime_patch)
        self.assertIn("std::clamp<u64>(kib, 4, 4096)", runtime_patch)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-4096}"', launcher)
        self.assertIn('GOW3_PREP_WORKERS="${GOW3_PREP_WORKERS:-0}"', launcher)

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

    def test_gpu_savings_are_not_projected_from_a_resolution_change(self):
        root = Path(__file__).resolve().parents[1]
        archive = (root / "android-launcher/app/src/main/java/com/gow3/android/data/LogArchive.kt").read_text()
        self.assertIn("GPU savings vs baseline | not estimated", archive)
        self.assertNotIn("720p->540p", archive)


if __name__ == "__main__":
    unittest.main()
