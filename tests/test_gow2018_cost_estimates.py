"""Synthetic CPU fault-window estimate calibrated to the latest R65 scene log."""
import math
from pathlib import Path
import unittest


def fault_window_saved_ms(protect_ms: float, observed_calls: int, touched_pages: int,
                          candidate_pages_per_window: int = 128,
                          credited_fraction: float = 0.25) -> tuple[float, int, int]:
    """One synthetic contiguous stream; credit only 25% of observed protect time."""
    projected_calls = math.ceil(touched_pages / candidate_pages_per_window)
    avoided = max(0, observed_calls - projected_calls)
    saved = protect_ms * credited_fraction * avoided / observed_calls
    return saved, projected_calls, avoided


class SyntheticCriticalCostEstimates(unittest.TestCase):
    def test_1m_fault_window_exceeds_one_ms_on_recent_critical_stall(self):
        # Latest captured stall: protect=26.6ms, 177 calls, 11,429 pages.
        saved, projected_calls, avoided = fault_window_saved_ms(
            26.6, 177, 11_429, candidate_pages_per_window=256)
        self.assertEqual(projected_calls, 45)
        self.assertEqual(avoided, 132)
        self.assertAlmostEqual(saved, 4.9593, places=3)
        self.assertGreater(saved, 1.0)

    def test_1m_fault_window_is_default_in_runtime_and_launcher(self):
        root = Path(__file__).resolve().parents[1]
        runtime_patch = (root / "tools/android/bionic/gow2018-r68.patch").read_text()
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("env ? std::strtoull(env, nullptr, 10) : 1024", runtime_patch)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-1024}"', launcher)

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
    cpu, calls, avoided = fault_window_saved_ms(26.6, 177, 11_429, candidate_pages_per_window=256)
    print(f"CPU synthetic fault window: projected calls=177->{calls}, avoided={avoided}; conservative saved={cpu:.2f}ms/stall")
    unittest.main()
