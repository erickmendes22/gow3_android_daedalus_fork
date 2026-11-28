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
        self.assertIn("ShaderBinaryVersion = 9u", (VK / "vk_pipeline_serialization.cpp").read_text())
    def test_preparation_keeps_real_hazards(self):
        s = (VK / "vk_runtime.cpp").read_text()
        prepare = s.split("void Runtime::PrepareUntrackedShaderAccess()", 1)[1].split("void Runtime::CompleteUntrackedShaderAccess", 1)[0]
        self.assertIn("bool(memory_barrier.srcAccessMask)", prepare)
        self.assertIn("buffer_hazard_pending", prepare)
        self.assertIn("FlushBarriers(force)", prepare)
        after = s.split("void Runtime::CompleteUntrackedShaderAccess", 1)[1].split("void Runtime::FlushBarriers", 1)[0]
        self.assertIn("FlushBarriers(true)", after)
        self.assertEqual((VK / "vk_rasterizer.cpp").read_text().count("runtime.PrepareUntrackedShaderAccess();"), 5)
    def test_host_only_eop_does_not_flush_draws(self):
        s = (VK / "vk_scheduler.cpp").read_text()
        callback = s.split("void Scheduler::SignalAfterHostCopies", 1)[1].split("void Scheduler::WaitDeferredSignals", 1)[0]
        self.assertIn("RecordBatchState([signal", callback)
        self.assertIn("Gow3Copy::AfterCopies", callback)
        self.assertIn("KickRecording(true)", callback)
if __name__ == "__main__":
    unittest.main()
