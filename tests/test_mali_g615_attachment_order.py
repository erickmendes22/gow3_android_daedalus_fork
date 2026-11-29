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
        scope = s.split("void Scheduler::EndRendering(bool switching_attachments)", 1)[1].split("void Scheduler::TraceDirectRecording", 1)[0]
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
        self.assertIn('GetModelName().find("Mali-G720")', s)
        self.assertIn("GOW3_MALI_G720_ATTACHMENT_ORDER", s)
        self.assertIn("mali_g615_attachment_order || (mali_g720_attachment_order && switching_attachments)", s)
        begin = s.split("void Scheduler::BeginRendering", 1)[1].split("void Scheduler::EndRendering", 1)[0]
        self.assertLess(begin.index("EndRendering(true);"), begin.index("is_rendering = true;"))
        self.assertEqual(s.count("EndRendering(true);"), 1)
if __name__ == "__main__": unittest.main()
