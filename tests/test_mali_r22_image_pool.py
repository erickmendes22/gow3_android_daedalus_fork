"""R22 contracts: exact-key recycling, bounded prewarming and safe alias retirement."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
TC = ROOT / "gpu/shadps4/video_core/texture_cache"
class R22ImagePool(unittest.TestCase):
    def test_prewarm_uses_exact_runtime_key_and_counts_consumption(self):
        s = (TC / "image.cpp").read_text()
        self.assertIn("e.allocator == allocator && SameBcCreate(e.create, raw)", s)
        self.assertIn("GOW3_MALI_PREWARM_LOOKUP_HIT", s)
        self.assertIn("GOW3_MALI_POOL_KEY_MISS", s)
        self.assertIn("ReturnBcImage(allocator, ci, image, allocation, info.size, true)", s)
        self.assertIn("etc2_128.mipLevels = 7", s)
        self.assertIn("auto etc2_1024x512 = etc2_512;", s)
        self.assertIn("etc2_1024x512.extent.width = 1024;", s)
        self.assertIn("auto etc2_2048x1024 = etc2_1024;", s)
        self.assertIn("etc2_2048x1024.extent = vk::Extent3D{2048, 1024, 1};", s)
        self.assertIn("newer_copies >= 1", s)
        self.assertIn("if (pool.bytes + bytes > PoolLimit(raw)) return false;", s)
        self.assertIn("VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT", s)
    def test_alias_retire_keeps_guest_authority_and_gpu_lifetime(self):
        s = (TC / "texture_cache.cpp").read_text()
        a = s.split("const bool clean_alias_retirable =", 1)[1].split("const bool can_retire_alias", 1)[0]
        for check in ("is_bc_layout_pair", "cache_image.tick_accessed_last < scheduler.CurrentTick()",
                      "ImageFlagBits::GpuDirty | ImageFlagBits::GpuModified",
                      "!cache_image.binding.is_target", "!cache_image.binding.is_bound",
                      "scheduler.IsFree(cache_image.tick_accessed_last)"):
            self.assertIn(check, a)
        self.assertIn("FreeImage(cache_image_id, clean_alias_retirable);", s)
        self.assertIn("scheduler.DeferOperation(std::move(reclaim))", s)
        self.assertIn("registered_guest_bytes += registered_bytes", s)
        self.assertIn("registered_guest_bytes -= registered_bytes", s)
        self.assertIn("registered_wide_bytes += registered_bytes", s)
        self.assertIn("registered_wide_bytes -= registered_bytes", s)
        self.assertIn("GOW3_WIDE_ALIAS_REUSE", s)
        self.assertIn("total_used_memory = instance.GetDeviceMemoryUsage()", s)
    def test_compose_same_version_and_ci(self):
        s = (ROOT / "android-launcher/settings.gradle.kts").read_text()
        self.assertIn('requested.id.id == "org.jetbrains.kotlin.plugin.compose"', s)
        self.assertIn('useModule("org.jetbrains.kotlin:compose-compiler-gradle-plugin:${requested.version}")', s)
if __name__ == "__main__": unittest.main()
