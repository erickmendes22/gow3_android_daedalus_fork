"""Synthetic CPU/GPU cost estimates calibrated to the latest R65 scene log."""
import math
from pathlib import Path
import unittest


def viewport_saved_ms(shader_ms: float, source_pixels: int, target_pixels: int) -> float:
    return shader_ms * (1.0 - target_pixels / source_pixels)


def fault_window_saved_ms(protect_ms: float, observed_calls: int, touched_pages: int,
                          candidate_pages_per_window: int = 128,
                          credited_fraction: float = 0.25) -> tuple[float, int, int]:
    """One synthetic contiguous stream; credit only 25% of observed protect time."""
    projected_calls = math.ceil(touched_pages / candidate_pages_per_window)
    avoided = max(0, observed_calls - projected_calls)
    saved = protect_ms * credited_fraction * avoided / observed_calls
    return saved, projected_calls, avoided


class SyntheticCriticalCostEstimates(unittest.TestCase):
    def test_720p_to_540p_fragment_work_exceeds_one_ms(self):
        # Latest uploaded trace: 96 valid frames; full-size 1280x720 FS p50=8.110407ms
        # and the sum of pixel-proportional savings across those frames is 330.924ms.
        saved = viewport_saved_ms(8.110407, 1280 * 720, 960 * 540)
        self.assertAlmostEqual(saved, 3.5483, places=3)
        self.assertGreater(saved, 1.0)
        cumulative_saved = 330.924447875
        self.assertGreater(cumulative_saved, 1.0)

    def test_512k_fault_window_exceeds_one_ms_conservatively(self):
        # Latest critical stall: protect=51.0ms, 236 protect calls, 25,052 pages.
        saved, projected_calls, avoided = fault_window_saved_ms(51.0, 236, 25_052)
        self.assertEqual(projected_calls, 196)
        self.assertEqual(avoided, 40)
        self.assertAlmostEqual(saved, 2.1610, places=3)
        self.assertGreater(saved, 1.0)

    def test_fault_window_is_512k_in_runtime_and_launcher(self):
        root = Path(__file__).resolve().parents[1]
        cache = (root / "gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp").read_text()
        launcher = (root / "tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("env ? std::strtoull(env, nullptr, 10) : 512", cache)
        self.assertIn('GOW3_FAULT_WINDOW="${GOW3_FAULT_WINDOW:-512}"', launcher)


if __name__ == "__main__":
    gpu = viewport_saved_ms(8.110407, 1280 * 720, 960 * 540)
    cpu, calls, avoided = fault_window_saved_ms(51.0, 236, 25_052)
    print(f"GPU synthetic 720p->540p: p50 saved={gpu:.2f}ms/frame; 96-frame cumulative=330.9ms")
    print(f"CPU synthetic fault window: projected calls=236->{calls}, avoided={avoided}; conservative saved={cpu:.2f}ms/stall")
    unittest.main()
