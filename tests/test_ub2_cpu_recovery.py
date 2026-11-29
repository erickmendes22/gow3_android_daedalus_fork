"""Preserve 2010832 submission behavior and compact recorder contract."""
import pathlib
import hashlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
VK=ROOT/"gpu/shadps4/video_core/renderer_vulkan"
def git_blob(path):
    data=path.read_bytes()
    return hashlib.sha1(b"blob "+str(len(data)).encode()+b"\0"+data).hexdigest()
class CpuRecovery(unittest.TestCase):
    def test_exact_recovery(self):
        self.assertEqual(git_blob(VK/"vk_resource_pool.cpp"),"157d2824903e61d780f9ffba59bc846b757cbc26")
        self.assertEqual(git_blob(VK/"vk_semaphore.cpp"),"4e1e39680fdd109c06e6857daa085ab22856d846")
    def test_compact_path(self):
        src=(VK/"vk_pipeline_common.cpp").read_text()
        self.assertIn("const auto descriptors_only = [layout,update]",src)
        self.assertIn("submit_payload(descriptors_only);",src)
        self.assertIn("if(write_constants || !compact_recorder)",src)
        self.assertIn('GOW3_UB2_COMPACT_RECORDER',src)
    def test_exit_record(self):
        src=(ROOT/"android-launcher/app/src/main/java/ro/cobrabm/fexdroid/GameActivity.java").read_text()
        self.assertIn('UB2_GAME_EXIT code=',src)
        self.assertIn('logs/last-game-exit.log',src)
        self.assertIn('int code=launched.waitFor();',src)
