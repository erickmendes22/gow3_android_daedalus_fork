"""Regression contracts for R20 memory and UB2 ports."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
def read(p): return (ROOT / p).read_text()
VK = "gpu/shadps4/video_core/renderer_vulkan/"
TC = "gpu/shadps4/video_core/texture_cache/"
class R20(unittest.TestCase):
    def test_memory_profile_preserves_inflight_ownership(self):
        p = read(VK + "vk_staging_buffer_pool.cpp")
        self.assertIn("LOW_MEMORY_STAGING_LIMIT = 32_MB", p)
        self.assertIn("LOW_MEMORY_IDLE_FRAMES = 90", p)
        self.assertIn("entry.held || frame - entry.last_used_frame", p)
        self.assertIn("!scheduler.IsFree(entry.tick)", p)
        self.assertIn("!scheduler.IsFree(block.buffer->LastTick())", p)
        self.assertIn("std::scoped_lock lock{pool_mutex}", p)
        g = read(TC + "texture_cache.cpp")
        self.assertIn("budget -= headroom", g)
        self.assertIn("headroom = 384_MB", g)
        self.assertIn("clean_scan_budget = 512", g)
        self.assertIn("ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified", g)
        self.assertIn("image.binding.is_bound || image.binding.is_target", g)
    def test_copy_pool_waits_keep_helping_and_order(self):
        c = read("gpu/shim/gow3_copy.cpp")
        self.assertIn("done_cv.wait(lk", c)
        self.assertIn("async_tasks.front().epoch <= last_required_epoch", c)
        self.assertIn("retired_epoch.store(epoch_base, std::memory_order_release)", c)
        self.assertIn("done_cv.notify_all()", c)
        self.assertIn("RunAsync(task)", c)
    def test_ubo_device_budget_and_native_storage(self):
        i = read(VK + "vk_instance.cpp")
        h = read("gpu/shadps4/shader_recompiler/info.h")
        self.assertIn("maxPerStageDescriptorUniformBuffers", i)
        self.assertIn("maxDescriptorSetUniformBuffers / 2", i)
        self.assertIn("index >= uniform_buffer_slots", h)
        self.assertIn("size + uniform_buffer_alignment - 1", h)
        self.assertIn("vk::AccessFlagBits2::eUniformRead | write_flag", read(VK + "vk_rasterizer.cpp"))
if __name__ == "__main__": unittest.main()
