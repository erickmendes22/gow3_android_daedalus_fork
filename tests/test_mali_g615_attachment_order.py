"""Source contract for a scheduler-level attachment dependency on G615."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"
class G615AttachmentOrder(unittest.TestCase):
    def test_scoped_after_end_before_next_begin(self):
        s = (VK / "vk_scheduler.cpp").read_text()
        self.assertIn('GetModelName().find("Mali-G615")', s)
        self.assertIn('GOW3_MALI_G615_ATTACHMENT_ORDER', s)
        scope = s.split("void Scheduler::EndRendering(", 1)[1].split("void Scheduler::TraceDirectRecording", 1)[0]
        self.assertLess(scope.index("cmdbuf.endRendering()"), scope.index("cmdbuf.pipelineBarrier2("))
        self.assertIn("eColorAttachmentWrite", scope)
        self.assertIn("eDepthStencilAttachmentWrite", scope)
        self.assertIn("eColorAttachmentRead", scope)
        self.assertIn("eDepthStencilAttachmentRead", scope)
        self.assertIn("if (attachment_dependency.srcStageMask)", scope)
        self.assertNotIn("eAllCommands", scope)
        self.assertNotIn("waitIdle(", scope)
        self.assertNotIn("work_semaphore.Wait(", scope)
        self.assertIn("u64{1} << 61", scope)
    def test_g720_orders_direct_render_scope_switches(self):
        s = (VK / "vk_scheduler.cpp").read_text()
        self.assertIn("instance.IsMaliG720()", s)
        self.assertIn("GOW3_MALI_G720_ATTACHMENT_ORDER", s)
        self.assertIn("mali_g615_attachment_order || (mali_g720_attachment_order && switching_attachments)", s)
        begin = s.split("void Scheduler::BeginRendering", 1)[1].split("void Scheduler::EndRendering", 1)[0]
        self.assertLess(begin.index("EndRendering(true);"), begin.index("is_rendering = true;"))
        self.assertEqual(s.count("EndRendering(true);"), 1)

    def test_g720_is_recognized_under_both_driver_names(self):
        instance = (VK / "vk_instance.h").read_text()
        texture_cache = (VK.parent / "texture_cache" / "texture_cache.cpp").read_text()
        classifier = instance.split("bool IsMaliG720() const", 1)[1].split("\n    }", 1)[0]
        self.assertIn('model.starts_with("Mali-G720 ")', classifier)
        self.assertIn('model.starts_with("PanVK-G720 ")', classifier)
        self.assertLess(classifier.index("vk::DriverId::eMesaPanvk"), classifier.index('"PanVK-G720"'))
        self.assertIn("properties.vendorID != 0x13B5", classifier)
        self.assertEqual(texture_cache.count("instance.IsMaliG720()"), 2)

    def test_panvk_mc7_also_orders_transfer_and_submit_boundaries(self):
        scheduler = (VK / "vk_scheduler.cpp").read_text()
        runtime = (VK / "vk_runtime.cpp").read_text()
        self.assertIn('GetModelName().ends_with(" MC7")', scheduler)
        self.assertIn("instance.GetDriverID() == vk::DriverId::eMesaPanvk", scheduler)
        self.assertIn("(mali_g720_mc7_attachment_order && !attachment_dependency_provided)", scheduler)
        flush = runtime.split("void Runtime::FlushBarriers(", 1)[1]
        self.assertIn("bool(attachment_memory.srcStageMask)", flush)
        self.assertIn("force_buffer_barrier && decision.emit_memory && !local_buffers", flush)
        self.assertIn("scheduler.EndRendering(false, orders_attachments)", flush)

    def test_snapdragon_sampler_memo_uses_exact_inputs_and_tracks_eviction(self):
        texture_cache = (VK.parent / "texture_cache" / "texture_cache.cpp").read_text()
        sampler = texture_cache.split("vk::Sampler TextureCache::GetSampler", 1)[1].split(
            "void TextureCache::RegisterImage", 1
        )[0]
        lookup = sampler.index("memo->descriptor == sampler")
        self.assertLess(sampler.index("std::scoped_lock lock{samplers_mutex}"), lookup)
        self.assertLess(sampler.index("AmdGpu::BorderColor::Custom"), lookup)
        self.assertIn("memo->depth == is_depth", sampler)
        self.assertIn("memo->lod_bias_bits == bias_bits", sampler)
        self.assertLess(lookup, sampler.index("samplers.try_emplace"))
        self.assertIn("sampler_lru_cache.Touch(memo->lru_id, gc_tick)", sampler)
        gc = texture_cache.split("void TextureCache::GarbageCollectSamplers()", 1)[1].split(
            "void TextureCache::RunGarbageCollector", 1
        )[0]
        self.assertLess(gc.index("std::scoped_lock lock{samplers_mutex}"), gc.index("memo = {}"))
        self.assertLess(gc.index("memo = {}"), gc.index("samplers.erase(hash)"))
if __name__ == "__main__": unittest.main()
