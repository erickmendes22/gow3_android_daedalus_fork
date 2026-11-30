import pathlib
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
JAVA = ROOT/'android-launcher/app/src/main/java'
FEX = JAVA/'ro/cobrabm/fexdroid'

class DualRelease(unittest.TestCase):
    def test_runtime_and_presenter_same_fixed_route(self):
        manager=(FEX/'GpuDriverManager.java').read_text()
        installer=(FEX/'RuntimeInstaller.java').read_text()
        presenter=(FEX/'Gow3Present.java').read_text()
        game=(FEX/'GameActivity.java').read_text()
        prep=(FEX/'Arm64Preparation.java').read_text()
        self.assertIn('maliRuntime=!adrenoCandidate() && maliCandidate()',manager)
        self.assertIn('if (!"com.gow3.android.bionic.ub2".equals(context.getPackageName())) return false;',manager)
        self.assertIn('mali ? "runtime.mali" : "runtime"',installer)
        self.assertIn('context.getAssets().open(asset+".payload")',installer)
        self.assertIn('GpuDriverManager.useMaliRuntime(context)',installer)
        self.assertIn('GpuDriverManager.useMaliRuntime(context)',presenter)
        self.assertIn('"gow3present_mali" : "gow3present"',presenter)
        self.assertIn('Gow3Present.initialize(this);',game)
        self.assertLess(game.index('Gow3Present.initialize(this);'),game.index('Gow3Present.start(holder'))
        self.assertIn('if (GpuDriverManager.useMaliRuntime(context))',prep)
    def test_release_and_top_hud(self):
        g=(ROOT/'android-launcher/app/build.gradle.kts').read_text()
        hud=(FEX/'PerfHudOverlay.java').read_text()
        self.assertIn('applicationId = "com.gow3.android.bionic.ub2"',g)
        self.assertIn('versionCode = 2010843',g)
        self.assertIn('versionName = "3.0.0 - Bionic"',g)
        self.assertNotIn('Daedalus UB2 Test',g)
        self.assertIn('vertical == 0 ? 0f',hud)
        self.assertIn('hudY = Math.max(0f, Math.min(y, maxY))',hud)
        self.assertIn('cutout.getBoundingRects()',hud)
    def test_packaging_has_exact_byte_comparison(self):
        stage=(ROOT/'tools/android/bionic/stage_dual_release.py').read_text()
        self.assertIn('Snapdragon asset or native binary replaced',stage)
        self.assertIn('unexpected runtime component changed',stage)
        self.assertIn('Shared packaged compiler differs',stage)
        self.assertIn('libgow3present_mali.so',stage)
        upgrade=(ROOT/'tools/android/bionic/stage_mali_upgrade.py').read_text()
        self.assertIn('relevant(old)-{PAYLOAD,HASH}',upgrade)
        self.assertIn('check_mali(original,upgraded,changes)',upgrade)
        self.assertIn('native_only=True',upgrade)
        release=(ROOT/'tools/android/bionic/stage_release_042.py').read_text()
        self.assertIn('set(after) == set(before) | {HOST}',release)
        self.assertIn('Native or static asset changed',release)
        new=(ROOT/'tools/android/bionic/stage_release_043.py').read_text()
        self.assertIn('relevant(old)-{PAYLOAD,HASH}',new)
        self.assertIn('BLOODFRAME: "lib/libbloodframe.so"',new)
        self.assertIn('Non-Mali asset or native binary changed',new)
if __name__=='__main__': unittest.main()
