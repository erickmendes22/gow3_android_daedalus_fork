from pathlib import Path
import unittest
R=Path(__file__).resolve().parents[1]
V=R/"gpu/shadps4/video_core"
class Beta3Ports(unittest.TestCase):
    def test_vma_budget_api_header(self):
        s=(V/"renderer_vulkan/vk_staging_buffer_pool.cpp").read_text()
        self.assertIn("#include <vk_mem_alloc.h>",s)
        self.assertLess(s.index('#include "video_core/renderer_vulkan/vk_instance.h"'),
                        s.index("#include <vk_mem_alloc.h>"))
        self.assertLess(s.index('#include "video_core/renderer_vulkan/vk_staging_buffer_pool.h"'),
                        s.index("#include <vk_mem_alloc.h>"))
        self.assertIn("VmaBudget budgets[VK_MAX_MEMORY_HEAPS]",s)
        self.assertIn("vmaGetHeapBudgets(instance.GetAllocator(), budgets)",s)
    def test_reclaim_never_touches_live_or_same_frame(self):
        s=(V/"renderer_vulkan/vk_staging_buffer_pool.cpp").read_text()
        p=s.split("bool StagingBufferPool::ReclaimForAllocation(",1)[1].split("void StagingBufferPool::TickFrame",1)[0]
        for x in ("e.held || e.last_used_frame == frame","e.tick >= current || e.tick > completed",
                  "tick >= current || tick > completed","ring.blocks.size() <= 1",
                  "vmaGetHeapBudgets", "128_MB"):
            self.assertIn(x,p)
        self.assertNotIn("scheduler.Wait(",p)
        self.assertNotIn("scheduler.Finish(",p)
        self.assertNotIn("scheduler.Flush(",p)
    def test_staging_retries_only_device_memory_exhaustion(self):
        s=(V/"renderer_vulkan/vk_staging_buffer_pool.cpp").read_text()
        buffer=(V/"buffer_cache/buffer.cpp").read_text()
        self.assertIn("result == VK_ERROR_OUT_OF_DEVICE_MEMORY && reclaim && reclaim()",buffer)
        self.assertIn("ReclaimForAllocation(BLOCK_SIZE, true)",s)
        self.assertIn("ReclaimForAllocation(allocation_size, true)",s)
        self.assertIn("!after_oom && (!found || headroom >= target)",s)
        self.assertIn("return freed != 0;",s)
        alloc=(V/"renderer_vulkan/vk_instance.cpp").read_text().split("void Instance::CreateAllocator()",1)[1]
        self.assertIn("supports_memory_budget) {\n        allocator_flags |= VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT;",alloc)
    def test_merge_before_gpu_copy_and_cpu_publication(self):
        s=(V/"buffer_cache/buffer_cache.cpp").read_text().split("void BufferCache::DownloadMemory(",1)[1].split("namespace {",1)[0]
        self.assertLess(s.index("CoalesceAdjacentCopies(copies)"),s.index("runtime.CopyBuffer("))
        self.assertLess(s.index("scheduler.Finish();"),s.index("memory->TryWriteBacking"))
    def test_beta_frame_overlap_and_readback_defaults(self):
        r=(R/"tools/android/bionic/run-bionic.sh").read_text()
        self.assertIn("GOW3_MALI_COALESCE_DOWNLOADS:-1",r)
        self.assertIn("GOW3_MALI_STAGING_PRESSURE_RECLAIM:-1",r)
        self.assertIn("GOW3_VK_MAX_IN_FLIGHT:-8",r)
        self.assertIn("export GOW3_STALE_READBACK=${GOW3_STALE_READBACK:-1}",r)
        self.assertIn("export GOW3_FRAMES_AHEAD=${GOW3_FRAMES_AHEAD:-$mali_frames_ahead}",r)

    def test_beta_readback_batches_at_eop_without_dropping_write_protection(self):
        cache = (V/"texture_cache/texture_cache.cpp").read_text()
        prefetch = cache.split("void TextureCache::PrefetchTinyReadback(",1)[1].split(
            "TextureCache::TakeTinyPrefetch",1)[0]
        submit = cache.split("void TextureCache::SubmitPendingReadbacks(",1)[1].split(
            "TextureCache::RecordImageDownload",1)[0]
        self.assertNotIn("if (UsesMaliStaleReadbacks()) return;",prefetch)
        self.assertLess(prefetch.index("IsMaliExposureReadback(i)"),prefetch.index("scheduler.Flush();"))
        self.assertLess(submit.index("if (UsesMaliStaleReadbacks()) return;"),
                        submit.index("scheduler.Flush();"))
        self.assertIn("stale_readbacks && !UsesMaliStaleReadbacks() && source == ReadbackSource::CpuWrite",cache)
        self.assertIn("tracker.UpdatePageWatchers<track, false>(address, size)",cache)
        self.assertIn("if (entry.watched) WatchReadback<false>(entry.address, entry.size)",cache)
        raster = (V/"renderer_vulkan/vk_rasterizer.cpp").read_text()
        eop = raster.split("void Rasterizer::ProcessDownloadImages()",1)[1]
        self.assertLess(eop.index("texture_cache.ProcessDownloadImages(true);"),
                        eop.index("texture_cache.ProcessDownloadImages();"))
if __name__=="__main__": unittest.main()
