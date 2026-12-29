"""Check that GOW18 configures FEX TSO in the active embedded context."""
import json
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]


class Gow18FexTsoPolicy(unittest.TestCase):
    def test_tso_modes_are_forced_off_and_verified_before_jit_creation(self):
        source = (ROOT / "cpu/guest_cpu_fex.cpp").read_text()
        options = ("TSOENABLED", "VECTORTSOENABLED",
                   "MEMCPYSETTSOENABLED", "HALFBARRIERTSOENABLED")
        reload_at = source.index("FEXCore::Config::ReloadMetaLayer();")
        context_at = source.index("CreateNewContext(features)")
        for option in options:
            set_at = source.index(f'CONFIG_{option}, "0"')
            self.assertGreater(set_at, reload_at)
            self.assertLess(set_at, context_at)
            self.assertIn(f"CONFIG_{option}).value_or(true)", source)
        self.assertIn("GOW18 FEX memory model: TSO=0", source)

    def test_packaged_json_also_disables_all_tso_modes(self):
        config = json.loads((ROOT / "tools/android/config/gow3-fex-compatible.json").read_text())
        for option in ("TSOEnabled", "VectorTSOEnabled",
                       "MemcpySetTSOEnabled", "HalfBarrierTSOEnabled"):
            self.assertEqual(config["Config"][option], "0")

    def test_vrs_removed_even_with_legacy_settings(self):
        launcher = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        screen = (ROOT / "android-launcher/app/src/main/java/com/gow3/android/feature/mods/ModsScreen.kt").read_text()
        self.assertIn("unset GOW2018_SELECTIVE_VRS55 GOW2018_EXPAND56", launcher)
        self.assertNotIn("GOW2018_SELECTIVE_VRS55=1", launcher)
        defaults = (ROOT / "tools/android/config/gow3-default.ini").read_text()
        self.assertNotIn("gow2018_selective_vrs55=1", defaults)
        self.assertNotIn("gow2018_selective_vrs55", screen)
        self.assertNotIn("setting gow2018_selective_vrs55", launcher)
        self.assertNotIn('setting gow2018_expand56', launcher)
        self.assertNotIn("Expand selective VRS", screen)


if __name__ == "__main__":
    unittest.main()
