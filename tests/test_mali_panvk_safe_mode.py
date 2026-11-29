"""Mali driver-specific stability defaults must not affect other GPUs."""
import os
from pathlib import Path
import subprocess
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNNER = ROOT / "tools/android/bionic/run-bionic.sh"
SCHEDULER = ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_scheduler.cpp"


class MaliPanvkSafetyTests(unittest.TestCase):
    def profile(self, driver, safe=None, frames=None, submit_limit=None, stale=None):
        source = RUNNER.read_text()
        block = 'case "${GOW3_VULKAN_DRIVER:-}" in' + source.split(
            'case "${GOW3_VULKAN_DRIVER:-}" in', 1
        )[1].split("# End Mali PanVK safe profile.", 1)[0]
        env = dict(os.environ)
        env["GOW3_VULKAN_DRIVER"] = driver
        # This unit test executes only the isolated shell profile with no
        # app-private runtime path ($base). Keep expensive BMP capture off here;
        # the actual experimental PanVK launcher defaults it on.
        env["GOW3_MALI_AUTOCAPTURE"] = "0"
        env["GOW3_MALI_CPU_SNAPSHOTS"] = "0"
        env.pop("GOW3_MALI_SAFE_MODE", None)
        env.pop("GOW3_FRAMES_AHEAD", None)
        env["TEST_MALI_FRAMES_AHEAD"] = "" if frames is None else frames
        for key, value in (("GOW3_VK_MAX_IN_FLIGHT", submit_limit), ("GOW3_STALE_READBACK", stale)):
            env.pop(key, None)
            if value is not None:
                env[key] = value
        if safe is not None:
            env["GOW3_MALI_SAFE_MODE"] = safe
        script = 'setting() { printf "%s" "$TEST_MALI_FRAMES_AHEAD"; }\n' + block + """
printf 'RESULT=%s:%s:%s:%s:%s:%s' \
    "${GOW3_GPU_COMPILER_WORKERS:-unset}" "${GOW3_BACKGROUND_WARMUP:-unset}" \
    "${GOW3_VK_MAX_IN_FLIGHT:-unset}" "${GOW3_FRAMES_AHEAD:-unset}" \
    "${GOW3_DEFERRED_READBACK:-unset}" "${GOW3_STALE_READBACK:-unset}"
"""
        run = subprocess.run(["sh", "-eu", "-c", script], env=env, text=True,
                             capture_output=True, check=True)
        return run.stdout.split("RESULT=", 1)[1]

    def test_panvk_uses_beta_frame_overlap_with_bounded_submissions(self):
        lib = "/private/libvulkan_panfrost.so"
        self.assertEqual(self.profile(lib), "1:1:8:2:1:1")
        self.assertEqual(self.profile(lib, frames="1"), "1:1:8:1:1:1")
        self.assertEqual(self.profile(lib, frames="0"), "1:1:8:0:1:1")

    def test_panvk_can_restore_strict_readback_and_shallow_queue(self):
        self.assertEqual(self.profile("/private/libvulkan_panfrost.so", submit_limit="2", stale="0"),
                         "1:1:2:2:1:0")

    def test_manual_warmup_opt_out_remains_supported(self):
        # A known crash-prone cache can still disable preloading explicitly.
        source = RUNNER.read_text()
        self.assertIn("GOW3_BACKGROUND_WARMUP=${GOW3_BACKGROUND_WARMUP:-1}", source)
        presenter = (ROOT /
            "gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp").read_text()
        self.assertIn("*background_warmup == '0'", presenter)

    def test_other_drivers_keep_existing_settings(self):
        for lib in ("/private/libvulkan_freedreno.so", "/system/libvulkan.so"):
            with self.subTest(lib=lib):
                self.assertEqual(self.profile(lib), "unset:unset:unset:unset:unset:unset")

    def test_opt_out_is_available(self):
        self.assertEqual(self.profile("/private/libvulkan_panfrost.so", "0"),
                         "unset:unset:unset:unset:unset:unset")

    def test_mali_shader_first_use_does_not_discard_graphics_draws(self):
        cache = (
            ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_pipeline_cache.cpp"
        ).read_text()
        header = (
            ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_pipeline_cache.h"
        ).read_text()
        rasterizer = (
            ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.cpp"
        ).read_text()
        self.assertIn("bool mali_sync_draws = false;", header)
        self.assertIn("vendorID == 0x13B5", cache)
        self.assertIn('std::getenv("GOW3_ANDROID_PORT")', cache)
        self.assertIn('std::getenv("GOW3_MALI_COMPLETE_DRAWS")', cache)
        self.assertIn("(!mali_sync_draws || mali_async_draw_wait) && compiler &&", cache)
        self.assertIn("GOW3_MALI_ASYNC_DRAW_WAIT", cache)
        self.assertIn("PublishShaders(true);", cache)
        self.assertIn("PublishGraphics(true);", cache)
        self.assertIn("if (ready != graphics_pipelines.end()) return ready->second.get();", cache)
        self.assertIn("if (!pipeline) {", rasterizer)
        self.assertIn("event=draw_skipped", rasterizer)
        self.assertIn("++g_gow3_pending_draws", cache)

    def test_attachmentless_render_area_uses_real_scissor_extent(self):
        scheduler = SCHEDULER.read_text()
        self.assertIn('GOW3_MALI_ATTACHMENTLESS_SCISSOR_AREA', scheduler)
        self.assertIn('!new_state.depth_stencil_attachment.has_depth', scheduler)
        self.assertIn('!new_state.depth_stencil_attachment.has_stencil', scheduler)
        self.assertIn('has_color_attachment |= bool(new_state.color_attachments[cb].image_view)', scheduler)
        self.assertIn('dynamic_state.scissors', scheduler)
        self.assertIn('effective_state.width = u16(', scheduler)
        self.assertIn('effective_state.height = u16(', scheduler)
        self.assertIn('render_state == effective_state', scheduler)
        self.assertIn('render_state = effective_state;', scheduler)

    def test_scheduler_has_bounded_queue_setting(self):
        source = SCHEDULER.read_text()
        self.assertIn('std::getenv("GOW3_VK_MAX_IN_FLIGHT")', source)
        self.assertIn("requested >= 1 && requested <= 8", source)
        self.assertIn("work_semaphore.Wait(signal_value - MaxAndroidInFlightSubmissions)", source)


if __name__ == "__main__":
    unittest.main()
