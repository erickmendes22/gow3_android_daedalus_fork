"""Execute the Android launch policy in a sandbox, without Vulkan or the game."""
import itertools
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
BIONIC = ROOT / "tools/android/bionic"
JAVA = ROOT / "android-launcher/app/src/main/java"
APP = JAVA / "com/gow3/android"
BRIDGE = JAVA / "ro/cobrabm/fexdroid"
SCRIPT = (BIONIC / "run-bionic.sh").read_text()


class Stability(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.key = "a" * 64
        self.driver = self.root / "gpu-drivers" / self.key / "turnip.so"
        self.cache = self.root / "gpu-recovery" / self.key
        self.logs = self.root / "diagnostics/logs"
        self.base = self.root / "gow3port"
        for path in (self.driver, self.base / "arm64/parallel/libgow3gpu.so",
                     self.logs / "work55/work55-1.csv", self.logs / "gpu-capture/request"):
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("sentinel")

    def policy(self, action, settings="", code=0):
        (self.base / "gow3.ini").write_text(settings)
        prefix = SCRIPT[:SCRIPT.index('probe="$runtime/bin/gow3-probe"')]
        prefix = prefix.replace("export PATH=/system/bin", "export PATH=/usr/bin:/bin")
        script = prefix + '\n' + SCRIPT[SCRIPT.index('export GOW92_VISIBILITY='):SCRIPT.index('export GOW92_NO_MIRRORS=')] + '\nenv\n'
        result = subprocess.run(["sh", "-c", script, "test", action], text=True,
            env={"FXD_FILES": str(self.root), "GOW3_CUSTOM_VULKAN_DRIVER": str(self.driver),
                 "GOW3_BIONIC_DRIVER": "custom"}, capture_output=True)
        self.assertEqual(result.returncode, code, result.stderr)
        return dict(line.split("=", 1) for line in result.stdout.splitlines()
                    if "=" in line and line.startswith(("GOW", "MESA_")))

    def test_recovery_and_offline_directories(self):
        crash = f"Host fault (signal 11) in {self.driver}+0x1\nExit 139\n"
        previous = self.logs / "previous-game.log"
        previous.write_text(crash)
        normal = self.policy("precompile")
        self.assertEqual(Path(normal["GOW3_GPU_USER_DIR"]).parent.parent, self.root / "gpu-r106")
        self.assertFalse(self.cache.exists())
        game = self.policy("game")
        self.assertTrue((self.cache / "isolated").exists())
        offline = self.policy("precompile")
        for key in ("GOW3_GPU_USER_DIR", "MESA_SHADER_CACHE_DIR"):
            self.assertEqual(game[key], offline[key])
            self.assertNotEqual(normal[key], game[key])
        self.assertEqual(offline["GOW3_DRIVER_CACHE_LOAD"], "0")
        self.assertEqual(offline["GOW3_GPU_COMPILER_WORKERS"], "1")
        previous.write_text(f"GOW2018 GPU recovery: level=1 driver={self.key}\n" + crash)
        cold = self.policy("game")
        for key in ("GOW3_PIPELINE_CACHE", "GOW3_DRIVER_CACHE", "GOW3_PARALLEL_WARMUP", "GOW3_PIPELINE_BINARIES"):
            self.assertEqual(cold[key], "0")
        self.policy("precompile", code=78)
        self.policy("precompile", "gow2018_cold_boot=0\n", 78)

    def test_preserve_capture_and_measurements(self):
        self.policy("precompile")
        self.policy("precompile", "gow2018_cold_boot=1\n")
        for name in ("work55/work55-1.csv", "gpu-capture/request"):
            self.assertEqual((self.logs / name).read_text(), "sentinel")

    def test_late_crash_does_not_disable_cache(self):
        normal = self.policy("game")
        (self.logs / "previous-game.log").write_text(
            f"GOW2018 buffers: id=1\nHost fault (signal 11) in {self.driver}+0x1\nExit 139\n")
        after = self.policy("game")
        self.assertFalse(self.cache.exists())
        for key in ("GOW3_GPU_USER_DIR", "MESA_SHADER_CACHE_DIR"):
            self.assertEqual(normal[key], after[key])
        for key in ("GOW3_DRIVER_CACHE", "GOW3_PIPELINE_CACHE"):
            self.assertNotEqual(after.get(key), "0")

    def test_bounds_and_queries(self):
        for visible, bounds in itertools.product(("0", "1", ""), repeat=2):
            env = self.policy("game", f"gow2018_visibility={visible}\ngow2018_bounds={bounds}\n")
            self.assertEqual(env["GOW3_PREDICATION"], "0")
            self.assertEqual(env["GOW94_BOUNDS"], "0")
            self.assertEqual(env["GOW3_AFFINITY_PROFILE"], "5")
        self.assertIn("visible92 && bounds94 && !skip92", (BIONIC / "gow2018-r93.patch").read_text())

    def test_legacy_overrides_do_not_change_automatic_settings(self):
        settings = (APP / "feature/settings/SettingsScreen.kt").read_text()
        mods = (APP / "feature/mods/ModsScreen.kt").read_text()
        for suffix in ("cold_boot", "isolation79", "readback_mode", "filter_alpha", "filter_add",
                       "filter_geometry", "visibility", "bounds", "depth_fix"):
            key = "gow2018_" + suffix
            self.assertNotIn(key, settings + mods)
            self.assertNotIn("setting " + key, SCRIPT)
        for profile in range(5):
            env = self.policy("game", f"gow2018_isolation79={profile}\ngow2018_readback_mode=3\nanisotropy=16\nframes_queued=1\n")
            for key, value in dict(GOW3_AFFINITY_PROFILE="5", GOW3_ANISOTROPY="0", GOW3_FRAMES_AHEAD="2",
                                   GOW2018_HDR_PIPELINE="1", GOW94_BOUNDS="0").items():
                self.assertEqual(env[key], value)

    def test_automatic_effects_on_upgrade(self):
        for action, bits in itertools.product(("game", "precompile"), itertools.product("01", repeat=3)):
            ini = "".join(f"gow2018_filter_{k}={v}\n" for k, v in zip(("alpha", "add", "geometry"), bits))
            env = self.policy(action, ini)
            for key in ("ALPHA", "ADD", "GEOMETRY"):
                self.assertEqual(env["GOW2018_FILTER_" + key], "1")
        dialog = (BRIDGE / "SettingsDialog.java").read_text()
        self.assertNotIn("gow2018_filter_", dialog)
        about = (APP / "feature/about/AboutScreen.kt").read_text()
        self.assertNotIn("LogCard(", about)
        self.assertNotIn(".clickable { }", about)

    def test_ui_contract(self):
        main = (APP / "MainActivity.kt").read_text()
        self.assertIn("Diagnostics.offlineLog(this)", main)
        self.assertIn("if (precompileRunning.value || pkgBusy.value) return@launch", main)
        self.assertLess(main.index("stopIfAttached"), main.index("precompileRunning.value = false"))
        self.assertIn("0, 5 -> readPipelinePrecompileResult", main)
        self.assertIn("loaded != total", main)
        dialog = (BRIDGE / "SettingsDialog.java").read_text().split("private void show2018()")[1].split("void show()")[0]
        for key in ("gow2018_shadows", "gow2018_aniso_cap", "render_resolution", "fps_limit"):
            self.assertIn('"'+key+'"', dialog)
            self.assertIn("setting "+key, SCRIPT)
        for key in ("gow2018_visibility", "gow2018_bounds", "disable_dynamic_shadows", "patch_startup_black_screen", "upscaler"):
            self.assertNotIn(key, dialog)

    def test_offline_commit_contract(self):
        vk = ROOT / "gpu/shadps4/video_core/renderer_vulkan"
        cache = (vk / "vk_pipeline_cache.cpp").read_text()
        owner = cache.split("void PipelineCache::StartDriverCache()")[1].split("void PipelineCache::StopDriverCache()")[0]
        self.assertLess(owner.index('std::getenv("GOW3_PRECOMPILE_ONLY")'), owner.index("state.worker ="))
        self.assertNotIn("result != VK_INCOMPLETE", cache.split("struct PipelineCache::DriverCacheState")[1].split("PipelineCache::LoadDriverCache")[0])
        serialization = (vk / "vk_pipeline_serialization.cpp").read_text()
        profile = serialization.split("bool PipelineCache::CheckCacheProfile()")[1].split("PipelineCache::WarmUpResult")[0]
        self.assertLess(profile.index("if (offline) {"), profile.index(".Clear()"))
        self.assertIn("persist_driver && SaveDriverCache()", serialization)
        presenter = (vk / "vk_presenter.cpp").read_text()
        self.assertIn("const bool complete = cache.Sync(ready)", presenter)
        self.assertIn('"save-failed"', presenter)
        self.assertIn('"save-failed"', (APP / "MainActivity.kt").read_text())

    def test_driver_and_launcher_labels(self):
        import xml.etree.ElementTree as ET
        for locale in ("values", "values-pt-rBR"):
            tree = ET.parse(JAVA.parent / "res" / locale / "strings.xml")
            self.assertNotIn("V37", tree.find("./string[@name='gpu_driver_bundled']").text)
            self.assertIn("pipeline-precompile.log", tree.find("./string[@name='pipeline_precompile_failed_count']").text)
        home = (APP / "feature/home/HomeScreen.kt").read_text()
        settings = (APP / "feature/settings/SettingsScreen.kt").read_text()
        self.assertNotIn("GpuDriverCard()", home)
        self.assertIn("GpuDriverCard()", settings)
        self.assertIn("pipeline-precompile.log", home)
