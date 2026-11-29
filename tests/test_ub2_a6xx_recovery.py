"""Source contracts for the bounded dense CPU path and sample/rebind fixes."""
import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
VC=ROOT/"gpu/shadps4/video_core"
VK=VC/"renderer_vulkan"
class Recovery(unittest.TestCase):
    def test_dense_gates(self):
        src=(VK/"vk_scheduler.cpp").read_text()
        self.assertIn("DenseCpuQualified",src)
        self.assertIn("GOW3_UB2_A6XX_CPU",src)
        ras=(VK/"vk_rasterizer.cpp").read_text()
        self.assertIn("if (!buffer_cache.HasRetiredDenseArenas()) return;",ras)
        self.assertIn("if (redirected)",ras)
        self.assertIn("scheduler.InvalidateGraphicsBindings();",ras)
        buf=(VC/"buffer_cache/buffer_cache.cpp").read_text()
        self.assertIn("dense_touch.Forget(arena);",buf)
        self.assertIn("dense_touch.ShouldTouch(arena, dense_epoch, tick)",buf)
        pc=(VK/"vk_pipeline_common.cpp").read_text()
        self.assertIn("partial_enabled && instance.SupportsSparseBuffers()",pc)
    def test_texture_rebind(self):
        src=(VK/"vk_rasterizer.cpp").read_text()
        start=src.index("auto& [image_id, desc_ptr] = image_bindings[binding_index];")
        end=src.index("BindSamplers(stage, prepared, binding, write_index);",start)
        block=src[start:end]
        self.assertLess(block.index("image_id = texture_cache.FindImage(rebind_desc);"),
                        block.index("const auto& desc = *desc_ptr;"))
        tex=(VC/"texture_cache/texture_cache.cpp").read_text()
        self.assertIn("slot_image_views[memo->view_id].info == desc.view_info",tex)
        self.assertIn("(image.backing->num_samples > 1) == (image.info.num_samples > 1)",tex)
    def test_physical_samples(self):
        src=(VK/"vk_runtime.cpp").read_text()
        self.assertIn("needs_resolve = src->backing->image.image_ci.samples",src)
        self.assertIn("direct_copy = src_samples == dst_samples",src)
        self.assertIn("static_cast<u32>(dst_samples)",src)
        self.assertIn("src_samples != vk::SampleCountFlagBits::e1",src)
        self.assertIn("scene-branch-applied",(ROOT/"scripts/launch_env.py").read_text())
    def test_host_preflight(self):
        src=(ROOT/"tools/android/bionic/run-bionic.sh").read_text()
        self.assertLess(src.index('"$probe" --aot-host-check'),src.index('"$python" "$base/scripts/aot_local.py" --prepare'))
        self.assertIn("ub2_aot_missing(caps)",(ROOT/"src/probe.c").read_text())
    def test_wait_mask_capacity(self):
        src=(VK/"vk_scheduler.cpp").read_text()
        self.assertIn("std::array<vk::PipelineStageFlags, 4> wait_stage_masks",src)
