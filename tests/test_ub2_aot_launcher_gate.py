import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
JAVA=ROOT/'android-launcher/app/src/main/java'

class LauncherGate(unittest.TestCase):
    def test_launch_routes(self):
        main=(JAVA/'com/gow3/android/MainActivity.kt').read_text()
        game=(JAVA/'ro/cobrabm/fexdroid/GameActivity.java').read_text()
        home=(JAVA/'com/gow3/android/feature/home/HomeScreen.kt').read_text()
        prep=(JAVA/'ro/cobrabm/fexdroid/Arm64Preparation.java').read_text()
        runner=(ROOT/'tools/android/bionic/run-bionic.sh').read_text()
        self.assertIn('onStartGame = { requestLaunch(true) }',main)
        self.assertIn('onCompileAot = { requestLaunch(false) }',main)
        self.assertIn('if (code == 0)',main)
        self.assertIn('launchWhenResumed = true',main)
        self.assertIn('enabled = !aotBusy && !pkgInstallBusy',home)
        self.assertNotIn('showAotCompilation',game)
        self.assertNotIn('ACTION_COMPILE_AOT',game)
        self.assertIn('code==7',game)
        self.assertIn('main.post(this::returnToArm64Launcher)',game)
        self.assertIn('if (code==0 && validated)',prep)
        self.assertIn('cache_only=--require-cache',runner)
        self.assertIn('if [ "$result" = 7 ]; then exit 7; fi',runner)
        self.assertIn('"aot-compile"',prep)

if __name__=='__main__': unittest.main()
