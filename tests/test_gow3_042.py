"""Execute the actual runner gate with distinct native exit statuses."""
from pathlib import Path
import os
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
RUNNERS = [ROOT/"tools/android/bionic/run-bionic.sh",
           ROOT/"tools/android/bionic/release_mali/run-bionic.sh"]

class Release042(unittest.TestCase):
    def test_host_gate_executes_before_gpu_and_classifies_errors(self):
        for path in RUNNERS:
            source = path.read_text()
            start = source.index("host_status=0")
            end = source.index("vulkan_status=ok", start)
            gate = source[start:end]
            self.assertNotIn('"$probe" --aot-host-check', source)
            self.assertIn('"$runtime/bin/gow3-aot-host-check" --aot-host-check', gate)
            self.assertLess(start, source.index('"$probe" --vulkan-only', end))
            with tempfile.TemporaryDirectory() as tmp:
                runtime = Path(tmp)
                (runtime/"bin").mkdir()
                for result, expected in ((0,0),(6,6),(8,5),(126,5),(127,5),(132,5),(139,5)):
                    helper = runtime/"bin/gow3-aot-host-check"
                    helper.write_text("#!/bin/sh\nexit "+str(result)+"\n")
                    helper.chmod(0o755)
                    call = subprocess.run(["sh","-eu","-c",gate],env={**os.environ,"runtime":tmp},
                                          text=True,capture_output=True)
                    self.assertEqual(call.returncode,expected,(path,result,call.stderr))
                    self.assertEqual("does not meet" in call.stderr,result==6)
                helper.unlink()
                missing = subprocess.run(["sh","-eu","-c",gate],env={**os.environ,"runtime":tmp},
                                         text=True,capture_output=True)
                self.assertEqual(missing.returncode,5)
                self.assertNotIn("does not meet",missing.stderr)
    def test_mali_deferred_physical_retirement_preserves_disjoint_store(self):
        mali=RUNNERS[1].read_text()
        self.assertIn("export GOW3_MALI_EAGER_COMPLETED_RETIRE=0",mali)
        self.assertIn("GOW3_MALI_BC_ALIAS_RETIRE=${GOW3_MALI_BC_ALIAS_RETIRE:-2}",mali)
        self.assertIn("GOW3_MALI_DISJOINT_STORE=${GOW3_MALI_DISJOINT_STORE:-1}",mali)
        self.assertNotIn("GOW3_MALI_EAGER_COMPLETED_RETIRE",RUNNERS[0].read_text())
    def test_session_record(self):
        game=(ROOT/"android-launcher/app/src/main/java/ro/cobrabm/fexdroid/GameActivity.java").read_text()
        self.assertIn("UB2_GAME_START started_ms=",game)
        self.assertEqual(game.count('new File(BASE,"logs/current-game-session.log")'),2)
        self.assertIn('new File(BASE,"logs/last-game-exit.log")',game)

if __name__ == "__main__":
    unittest.main()
