from pathlib import Path
import unittest
R=Path(__file__).resolve().parents[1]
class Release043(unittest.TestCase):
    def test_failed_session_retained(self):
        game=(R/"android-launcher/app/src/main/java/ro/cobrabm/fexdroid/GameActivity.java").read_text()
        nonzero=game.split("if (code!=0) {",1)[1].split("game=null;",1)[0]
        self.assertIn('new File(BASE,"logs/last-game-crash.log")',nonzero)
        self.assertIn("java.nio.file.StandardCopyOption.REPLACE_EXISTING",nonzero)
        self.assertIn('new File(BASE,"logs/last-game-exit.log")',nonzero)
    def test_pinned_native_build(self):
        w=(R/".github/workflows/gow3-ub2-aot-launcher-fix.yml").read_text()
        self.assertIn("gh run download 46518886299",w)
        self.assertIn("stage_release_043.py verify",w)
        self.assertIn("bash tools/android/build_framegen.sh",w)
        self.assertIn("GOW3_MALI_BLOODFRAME_SPIRV_ONLY: '1'",w)
        self.assertIn("test_mali_043_stability.py",w)
        self.assertIn("test_mali_043_perf.cpp",w)
if __name__=="__main__": unittest.main()
