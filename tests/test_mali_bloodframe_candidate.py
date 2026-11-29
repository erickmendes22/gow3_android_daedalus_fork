"""Source-contract checks for the Mali candidate, not runtime performance evidence."""
import pathlib
import unittest
ROOT = pathlib.Path(__file__).resolve().parents[1]
VK = ROOT / 'gpu/shadps4/video_core/renderer_vulkan'
class MaliBloodframeCandidate(unittest.TestCase):
    def test_cpu_route_is_distinct_and_optional(self):
        p = (VK / 'vk_presenter.cpp').read_text()
        l = (VK / 'gow3_lsfg.cpp').read_text()
        self.assertIn('lsfg && !swapchain.UsesCpuPresentation()', p)
        self.assertIn('lsfg && mali_cpu_async && is_game_frame', p)
        self.assertIn('PresentMaliLsfg(frame)', p)
        self.assertIn('sync_host = mali_cpu ||', l)
        self.assertIn('shared_format = mali_cpu ||', l)
        self.assertIn('if (!sync_host) scheduler.WaitSubmitted()', l)
        f = p.split('void Presenter::PresentMaliLsfg(Frame* frame)', 1)[1].split('bool Presenter::PresentWithLsfg', 1)[0]
        self.assertIn('PresentCpuPixels', f)
        self.assertIn('present_scheduler.Wait(tick)', f)
        self.assertIn('lsfg->RecordMaliPresented()', f)
        self.assertNotIn('swapchain.Image()', f)
        self.assertIn('resetFences(output.done)', f)
        self.assertIn('info.AddSignal(output.done)', f)
        self.assertNotIn('resetFences(frame->present_done)', f)
    def test_depth_stencil_store_is_preserved(self):
        r = (VK / 'vk_rasterizer.cpp').read_text()
        s = (VK / 'vk_scheduler.cpp').read_text()
        self.assertNotIn('GOW3_MALI_READONLY_DEPTH', r)
        for aspect in ('depth_attachment', 'stencil_attachment'):
            attachment = s.split(f'vk::RenderingAttachmentInfo {aspect} =', 1)[1].split('};', 1)[0]
            self.assertIn('.storeOp = vk::AttachmentStoreOp::eStore', attachment)
    def test_ci_packages_bloodframe(self):
        w = (ROOT / '.github/workflows/gow3-mali-double-fps-test-apk.yml').read_text()
        self.assertIn("GOW3_MALI_BLOODFRAME_BUILD: '1'", w)
        self.assertIn("GOW3_MALI_BLOODFRAME_SPIRV_ONLY: '1'", w)
        self.assertIn('test -s out/bionic/lib/libbloodframe.so', w)
if __name__ == '__main__':
    unittest.main()
