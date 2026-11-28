"""Check that only read-only pre-DMA dependencies are reduced."""
import pathlib
import unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"
class DmaPrecise(unittest.TestCase):
    def test_fault_bitmap_atomic_and_cache_version(self):
        s = (ROOT / "gpu/shadps4/shader_recompiler/backend/spirv/spirv_emit_context.cpp").read_text()
        self.assertIn("OpAtomicOr(U32[1], fault_ptr", s)
        self.assertNotIn("OpStore(fault_ptr, fault_value_masked)", s)
        self.assertIn("ShaderBinaryVersion = 10u", (VK / "vk_pipeline_serialization.cpp").read_text())
    def test_preparation_keeps_real_hazards(self):
        s = (VK / "vk_runtime.cpp").read_text()
        prepare = s.split("void Runtime::PrepareUntrackedShaderAccess()", 1)[1].split("void Runtime::CompleteUntrackedShaderAccess", 1)[0]
        self.assertIn("bool(memory_barrier.srcAccessMask)", prepare)
        self.assertIn("buffer_hazard_pending", prepare)
        self.assertIn("FlushBarriers(force)", prepare)
        after = s.split("void Runtime::CompleteUntrackedShaderAccess", 1)[1].split("void Runtime::FlushBarriers", 1)[0]
        self.assertIn("FlushBarriers(true)", after)
        self.assertEqual((VK / "vk_rasterizer.cpp").read_text().count("runtime.PrepareUntrackedShaderAccess();"), 5)
    def test_deferred_dma_epoch_retires_before_writes_or_fault_processing(self):
        runtime = (VK / "vk_runtime.cpp").read_text()
        raster = (VK / "vk_rasterizer.cpp").read_text()
        self.assertIn("check_read_access && bool(dma_pending_stages)", runtime)
        self.assertIn("handle->dma_visible", runtime)
        self.assertIn("!g615 && instance.GetVendorID()", runtime)
        self.assertIn("bool(memory_barrier.srcStageMask) || bool(dma_pending_stages)", runtime)
        self.assertIn("dma_pending_stages |= stages", runtime)
        self.assertIn("!dma_hazard_pending", runtime)
        self.assertIn("const bool retire_dma = decision.emit_memory && !local_buffers", runtime)
        self.assertIn("if (retire_dma) dma_pending_stages = {};", runtime)
        self.assertIn("handle->dma_visible", runtime)
        self.assertIn("dma_writer_pending |= handle->dma_visible", runtime)
        self.assertIn("dma_pending_stages = {};", runtime)
        self.assertIn("mali_dma_deferred && scheduler.IsRendering()", runtime)
        body = runtime.split("void Runtime::FlushBarriers(", 1)[1]
        self.assertNotIn("force_buffer_barrier = true;", body)
        self.assertIn("vk::MemoryBarrier2 attachment_memory{}", body)
        self.assertIn("memory_dependencies[memory_count++] = attachment_memory", body)
        self.assertIn("eDepthStencilAttachmentWrite", body)
        self.assertIn("eColorAttachmentWrite", body)
        self.assertIn("if (decision.retire_buffer_ranges)", body)
        self.assertIn("IsBufferAccessed(buffer, offset, copy_size, true)", runtime)
        self.assertIn("if (runtime.CanBatchDmaReads()) runtime.FlushBarriers(true);", raster)
        self.assertIn("stage->uses_dma && !runtime.CanBatchDmaReads()", raster)
        self.assertIn("b.buffer_type != Shader::BufferType::FaultBuffer", raster)
    def test_host_only_eop_does_not_flush_draws(self):
        s = (VK / "vk_scheduler.cpp").read_text()
        callback = s.split("void Scheduler::SignalAfterHostCopies", 1)[1].split("void Scheduler::WaitDeferredSignals", 1)[0]
        self.assertIn("RecordBatchState([signal", callback)
        self.assertIn("Gow3Copy::AfterCopies", callback)
        self.assertIn("KickRecording(true)", callback)
if __name__ == "__main__":
    unittest.main()
