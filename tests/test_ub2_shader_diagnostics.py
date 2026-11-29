"""The expensive 2010831 diagnostics must not remain in the release path."""
import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
VK=ROOT/"gpu/shadps4/video_core/renderer_vulkan"
class ShaderDiagnostics(unittest.TestCase):
    def test_no_export_or_probe_pipeline(self):
        shader=(VK/"vk_shader_util.cpp").read_text()
        self.assertNotIn("DumpUb2Spirv",shader)
        self.assertNotIn("ReportUb2DriverStats",shader)
        self.assertNotIn("eCaptureStatisticsKHR",shader)
        self.assertIn("Ub2ShaderExact::Optimize(code)",shader)
        self.assertIn("fallback=original",shader)
        self.assertIn('binary_directory /= "ub2-exact-v1"',(VK/"vk_graphics_pipeline.cpp").read_text())
    def test_compact_profile(self):
        profiler=(VK/"vk_gpu_profiler.cpp").read_text()
        self.assertNotIn("WriteGroupTimestamp",profiler)
        self.assertNotIn("CollectShaderGroups",profiler)
        self.assertIn("if (sampled && detail)",profiler)
        self.assertIn("UB2_COST_SUMMARY",profiler)
        self.assertIn('detail_env=std::getenv("GOW3_UB2_COST_DETAIL")',profiler)
        raster=(VK/"vk_rasterizer.cpp").read_text()
        self.assertEqual(raster.count("profile && profile->CensusEnabled()"),2)
