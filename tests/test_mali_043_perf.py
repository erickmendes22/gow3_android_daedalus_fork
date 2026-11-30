from pathlib import Path
import unittest
R=Path(__file__).resolve().parents[1]
VK=R/"gpu/shadps4/video_core/renderer_vulkan"
class Perf(unittest.TestCase):
    def test_group_retirement(self):
        lsfg=(VK/"gow3_lsfg.cpp").read_text()
        p=(VK/"vk_presenter.cpp").read_text()
        self.assertLess(lsfg.index("scheduler.Wait(host_output_tick)"),lsfg.index("if (!EnsureContext(width, height))"))
        self.assertIn("(chained || UsesHostOutputGroup()) ? vk::Fence{}",lsfg)
        self.assertIn("if (!UsesHostOutputGroup())",lsfg)
        self.assertIn("if (mali_host_output_group) info.uses_guest_host_copies = false",lsfg)
        self.assertIn("info.AddWait(ready, ready_tick)",lsfg)
        self.assertIn("if (batch && lsfg->UsesHostOutputGroup())",p)
        self.assertIn("lsfg->HostOutputGroupSubmitted(output_group_tick)",p)
        self.assertLess(p.index("cpu_scheduler.Flush(cpu_info)"),p.index("lsfg->HostOutputGroupSubmitted(output_group_tick)"))
    def test_upload_exact_ranges(self):
        p=(R/"gpu/shadps4/video_core/buffer_cache/buffer_cache.cpp").read_text()
        a=p.split("const Buffer* BufferCache::UploadCopies",1)[1]
        b=a.split("if (MaliInlineUpload::Eligible",1)[1].split("return staging.buffer;",1)[0]
        self.assertLess(a.index("texture_cache.ResolveReadbacks"),a.index("MaliInlineUpload::Eligible"))
        self.assertIn("CopyResolvedImageBacking(copy.dstOffset, staging.mapped + copy.srcOffset, copy.size)",b)
        self.assertIn("copy.srcOffset += staging.offset",b)
        self.assertIn("copy.dstOffset -= arena->cpu_addr",b)
        self.assertEqual(b.count("staging.Flush()"),1)
        self.assertNotIn("QueueCopy",b)
if __name__=="__main__": unittest.main()
