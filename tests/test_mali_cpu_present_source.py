"""Mali PanVK CPU presentation isolation and source-contract checks.
This is a host-side preflight; only the native CI job compiles GPU code.
"""
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
PRESENTER = (ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp").read_text()
SWAPCHAIN = (ROOT / "gpu/shadps4/video_core/renderer_vulkan/vk_swapchain_ahb.cpp").read_text()
LAUNCHER = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
LSFG = (ROOT / "gpu/shadps4/video_core/renderer_vulkan/gow3_lsfg.cpp").read_text()


class MaliCpuPresentContract(unittest.TestCase):
    def test_panvk_only_default_not_adreno(self):
        self.assertIn("*/libvulkan_panfrost.so)", LAUNCHER)
        self.assertIn('export GOW3_MALI_CPU_PRESENT=${GOW3_MALI_CPU_PRESENT:-1}', LAUNCHER)
        self.assertIn('if (swapchain.UsesCpuPresentation())', PRESENTER)
        self.assertIn('const vk::Image swapchain_image = swapchain.Image();', PRESENTER)

    def test_cpu_writable_linear_ahb_and_fence_retirement(self):
        self.assertIn("AHARDWAREBUFFER_USAGE_CPU_WRITE_OFTEN", SWAPCHAIN)
        self.assertIn("AHardwareBuffer_lock(", SWAPCHAIN)
        self.assertIn("AHardwareBuffer_unlock(", SWAPCHAIN)
        self.assertIn("while (!WaitSyncFile(fd, 1000))", SWAPCHAIN)
        self.assertIn("client.SendFrame(generation, image_index, frame_counter, width, height, -1)", SWAPCHAIN)
        self.assertIn("if (cpu_present) return;", SWAPCHAIN)

    def test_raw_rgba8_gpu_readback_and_frame_diagnostic(self):
        self.assertIn("cmdbuf.copyImageToBuffer(readback_image", PRESENTER)
        self.assertIn("vmaInvalidateAllocation(", PRESENTER)
        # Readback must wait for its own fence, not stall every GPU queue.
        complete = PRESENTER.split("void Presenter::CompleteMaliCpuPresentation(", 1)[1].split("bool Presenter::IsVideoOutSurface", 1)[0]
        self.assertLess(complete.index("waitForFences(frame->present_done"), complete.index("vmaInvalidateAllocation("))
        self.assertNotIn("instance.GetDevice().waitIdle()", complete)
        self.assertIn("MALI_CPU_PRESENT_SOURCE frame=", PRESENTER)
        self.assertIn("swapchain.PresentCpuPixels(", PRESENTER)
        self.assertIn("frame->width, frame->height, frame->mali_capture_frame", PRESENTER)
        self.assertIn("ReportPresented(", PRESENTER)

    def test_panvk_frame_fence_wait_not_device_wide_idle(self):
        complete = PRESENTER.split("void Presenter::CompleteMaliCpuPresentation(",1)[1].split("bool Presenter::IsVideoOutSurface",1)[0]
        section = PRESENTER.split("void Presenter::Present(Frame*",1)[1].split("// gow3: the game frame is blitted",1)[0]
        self.assertIn("cpu_info.AddSignal(frame->present_done);", section)
        self.assertIn("waitForFences(frame->present_done, true, ~0ull)", complete)
        self.assertLess(complete.index("waitForFences("), complete.index("vmaInvalidateAllocation("))
        self.assertNotIn("const auto done = instance.GetDevice().waitIdle()", complete)

    def test_game_rgb_is_forced_opaque_for_android_compositor(self):
        # The PS4 framebuffer's alpha need not represent visual opacity.
        # Guard both the memcpy fast path and the resampling path, and keep
        # black letterbox pixels opaque to avoid blending with Android UI.
        self.assertIn("row[size_t(x) * 4 + 3] = 255;", SWAPCHAIN)
        self.assertGreaterEqual(SWAPCHAIN.count("row[size_t(x) * 4 + 3] = 255;"), 3)
        self.assertIn("alpha_nonzero={}/{} rgb_with_alpha={}/{}", PRESENTER)

    def test_frame_generation_optional_on_mali_cpu_present(self):
        create = LSFG.split("std::unique_ptr<Lsfg> Lsfg::Create", 1)[1].split("Lsfg::Lsfg", 1)[0]
        self.assertIn("if (!state.On())", create)
        self.assertIn('!EnvFlag("GOW3_MALI_BLOODFRAME", false)', create)
        self.assertIn('!EnvFlag("GOW3_MALI_ASYNC_PRESENT", true)', create)
        self.assertIn("vendorID != 0x13B5", create)
        self.assertIn("lsfg && !swapchain.UsesCpuPresentation()", PRESENTER)
        self.assertIn("lsfg && mali_cpu_async && is_game_frame && !is_reusing_frame", PRESENTER)
        self.assertIn("PresentMaliLsfg(frame);", PRESENTER)
        self.assertIn("sync_host = mali_cpu ||", LSFG)
        fg = PRESENTER.split("void Presenter::PresentMaliLsfg(", 1)[1].split("bool Presenter::PresentWithLsfg", 1)[0]
        self.assertLess(fg.index("present_scheduler.Wait(tick)"), fg.index("vmaInvalidateAllocation("))
        self.assertIn("swapchain.PresentCpuPixels(", fg)
        self.assertNotIn("instance.GetDevice().waitIdle()", fg)
        self.assertNotIn("swapchain.Image()", fg)


if __name__ == "__main__":
    unittest.main()
