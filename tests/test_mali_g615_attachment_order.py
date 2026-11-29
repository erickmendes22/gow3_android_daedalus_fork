"""Source contract for a scheduler-level attachment dependency for Mali."""
from pathlib import Path
import unittest
ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"
class MaliAttachmentOrder(unittest.TestCase):
    def test_scoped_after_end_before_next_begin(self):
        scheduler = (VK / "vk_scheduler.cpp").read_text()
        dependency = scheduler.split("Scheduler::RenderingAttachmentDependency()", 1)[1].split(
            "void Scheduler::EndRendering(", 1
        )[0]
        scope = scheduler.split("void Scheduler::EndRendering(", 1)[1].split(
            "void Scheduler::TraceDirectRecording", 1
        )[0]
        self.assertIn('GOW3_MALI_ATTACHMENT_ORDER', scheduler)
        self.assertIn("instance.GetVendorID() == 0x13B5", scheduler)
        for access in ("ColorAttachmentWrite", "DepthStencilAttachmentWrite",
                       "ColorAttachmentRead", "DepthStencilAttachmentRead"):
            self.assertIn("vk::AccessFlagBits2::e" + access, dependency)
        self.assertLess(scope.index("cmdbuf.endRendering()"), scope.index("cmdbuf.pipelineBarrier2("))
        self.assertNotIn("eAllCommands", dependency + scope)
        self.assertNotIn("waitIdle(", scope)
        self.assertNotIn("work_semaphore.Wait(", scope)
        self.assertIn("u64{1} << 61", scope)
        begin = scheduler.split("void Scheduler::BeginRendering", 1)[1].split(
            "Scheduler::RenderingAttachmentDependency", 1
        )[0]
        self.assertLess(begin.index("EndRendering();"), begin.index("is_rendering = true;"))

    def test_runtime_combines_dependencies_without_promoting_attachments(self):
        runtime = (VK / "vk_runtime.cpp").read_text()
        flush = runtime.split("void Runtime::FlushBarriers(", 1)[1]
        self.assertIn("const auto attachment_memory = scheduler.RenderingAttachmentDependency()", flush)
        self.assertIn("scheduler.RecordRenderingBarrier(", flush)
        self.assertIn("memory_dependencies[memory_count++] = attachment_memory", flush)
        self.assertNotIn("memory_barrier.srcAccessMask |= vk::AccessFlagBits2::eColorAttachmentWrite", flush)
        self.assertNotIn("memory_barrier.srcAccessMask |= vk::AccessFlagBits2::eDepthStencilAttachmentWrite", flush)
        self.assertIn("!buffer_dependency.srcAccessMask", flush)
        self.assertIn("buffer_dependency.dstAccessMask = {}", flush)
        self.assertEqual(flush.count("cmdbuf.pipelineBarrier2(info)"), 1)

    def test_runtime_policies_do_not_depend_on_device_names(self):
        for path in (VK / "vk_scheduler.cpp", VK / "vk_runtime.cpp",
                     VK.parent / "texture_cache" / "texture_cache.cpp"):
            self.assertNotIn("GetModelName()", path.read_text())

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
