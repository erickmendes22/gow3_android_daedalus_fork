"""Contract checks for diagnostic-only shader export and group timing."""
import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
VK=ROOT/"gpu/shadps4/video_core/renderer_vulkan"
class ShaderDiagnostics(unittest.TestCase):
    def test_actual_modules_exported(self):
        util=(VK/"vk_shader_util.cpp").read_text()
        self.assertIn("DumpUb2Spirv(code,cost.digest)",util)
        self.assertIn("std::filesystem::rename(temp,target,ec)",util)
        self.assertIn("UB2_SHADER_EXPORT incomplete=budget",util)
        runner=(ROOT/"tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn('GOW3_UB2_SHADER_DIR="$base/logs/ub2-shaders"',runner)
        self.assertIn("UB2_PIPELINE_STAGE",(VK/"vk_graphics_pipeline.cpp").read_text())
    def test_sampled_no_render_split_or_gpu_wait(self):
        profiler=(VK/"vk_gpu_profiler.cpp").read_text()
        group=profiler.split("void GpuProfiler::WriteGroupTimestamp",1)[1].split("void GpuProfiler::ObserveSubmission",1)[0]
        self.assertNotIn("EndRendering()",group)
        self.assertNotIn("eWait",group)
        self.assertIn("if (!group_sample[slice]) Collect(slice)",profiler)
        self.assertIn("group_sample[slice]=group_pool && (sample_frame & 255u)==0",profiler)
        scheduler=(VK/"vk_scheduler.cpp").read_text()
        self.assertIn("profiler->CloseShaderGroup()",scheduler)
        self.assertNotIn("AttachmentStoreOp::eNone",scheduler)
    def test_driver_statistics_disposable_pipeline(self):
        util=(VK/"vk_shader_util.cpp").read_text()
        self.assertIn("auto probe=info;",util)
        self.assertIn("device.createGraphicsPipelineUnique({},probe)",util)
        self.assertIn("eCaptureStatisticsKHR",util)
        self.assertIn("Ub2ExecutableStatsSupported()",(VK/"vk_graphics_pipeline.cpp").read_text())
