"""Native-only UB2 launch and packaging contracts."""
import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
class NativeOnly(unittest.TestCase):
    def test_runner(self):
        s=(ROOT/'tools/android/bionic/run-bionic.sh').read_text()
        self.assertNotIn('GOW3_CPU_AOT:-0',s)
        self.assertNotIn('FEX_APP_',s)
        self.assertNotIn('aot/backend',s)
        self.assertIn('--aot-host-check',s)
        self.assertIn('set -- "$aot/boot-native.bin"',s)
        self.assertIn('BB_AOT="$aot/libgow3aot.so"',s)
        self.assertLess(s.index('--aot-host-check'),s.index('--android --game'))
    def test_native_package(self):
        w=(ROOT/'.github/workflows/gow3-ub2-aot-launcher-fix.yml').read_text()
        self.assertNotIn('bash tools/android/bionic/build_cpu.sh',w)
        # This Mali update keeps the previous unified release CPU and ARM64 compiler.
        # Check that the actual dual payload verifier is mandatory, rather than
        # requiring a redundant FEX-free rebuild of unchanged binaries.
        self.assertIn('stage_mali_upgrade.py stage',w)
        self.assertIn('stage_mali_upgrade.py verify',w)
        self.assertIn('--dual-release',w)
        dual=(ROOT/'tools/android/bionic/stage_dual_release.py').read_text()
        self.assertIn('native_only=True',dual)
        self.assertIn('Shared packaged compiler differs',dual)
        stage=(ROOT/'tools/android/bionic/stage_ub2_aot.py').read_text()
        self.assertNotIn("'cpu-fex'",stage)
        self.assertIn("manifest['cpu_backend'] = 'arm64-aot-only'",stage)
        self.assertIn("items['cpu-aot'] == native_cpu",stage)
    def test_no_cpu_toggle(self):
        root=ROOT/'android-launcher/app/src/main/java'
        home=(root/'com/gow3/android/feature/home/HomeScreen.kt').read_text()
        game=(root/'ro/cobrabm/fexdroid/GameActivity.java').read_text()
        self.assertNotIn('chooseCpu',home)
        # The static home_cpu_aot resource label is valid; forbid the old preference.
        self.assertNotIn('"cpu_aot"',home)
        self.assertNotIn('"cpu_aot"',game)
        self.assertIn('R.string.home_cpu_aot',home)
        self.assertNotIn('home_cpu_standard',home)
        self.assertNotIn('home_cpu_summary',home)
        self.assertNotIn('showCpuMode',game)
        self.assertNotIn('Choose FEX',game)
        self.assertIn('GOW3_UB2_NATIVE_ONLY', (ROOT/'src/probe.c').read_text())
