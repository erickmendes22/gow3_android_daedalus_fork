"""Guard the known-good depth/stencil attachment store policy on UB2."""
import pathlib
import re
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
VULKAN = ROOT / "gpu/shadps4/video_core/renderer_vulkan"

class DepthStoreRecovery(unittest.TestCase):
    def test_scheduler_depth_stencil_use_store(self):
        scheduler = (VULKAN / "vk_scheduler.cpp").read_text()
        for name in ("depth_attachment", "stencil_attachment"):
            with self.subTest(attachment=name):
                m = re.search(
                    rf"const vk::RenderingAttachmentInfo {name}\s*=\s*\{{(.*?)\n    \}};",
                    scheduler, re.S,
                )
                self.assertIsNotNone(m)
                self.assertRegex(m.group(1), r"\.storeOp\s*=\s*vk::AttachmentStoreOp::eStore\s*,")
        self.assertNotIn("GOW3_UB2_DEPTH_STORE_NONE", scheduler)
        self.assertNotIn("Ub2ReadOnlyDepthStoreNone", scheduler)

    def test_census_keeps_explicit_disabled_store_flag(self):
        raster = (VULKAN / "vk_rasterizer.cpp").read_text()
        self.assertIn("constexpr bool depth_store_none=false;", raster)
        self.assertIn("depth_layout={}", raster)
        self.assertIn("depth_store_none={}", raster)
