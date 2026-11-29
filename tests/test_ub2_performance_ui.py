"""Protect against putting performance toggles in an unused launcher screen."""
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET

ROOT=Path(__file__).resolve().parents[1]
MAIN=ROOT/'android-launcher/app/src/main'
JAVA=MAIN/'java/com/gow3/android'
KEYS=('patch_msaa_1x','ub2_effect_vrs','ub2_texture_lod')

class ActivePerformanceMenu(unittest.TestCase):
    def test_active_routes_and_persistence(self):
        launcher=(JAVA/'ui/LauncherScreen.kt').read_text()
        self.assertIn('LauncherTab.HOME -> HomeScreen(', launcher)
        self.assertIn('LauncherTab.MODS -> ModsScreen()', launcher)
        home=(JAVA/'feature/home/HomeScreen.kt').read_text()
        mods=(JAVA/'feature/mods/ModsScreen.kt').read_text()
        self.assertNotIn('Ub2PerformanceOptions(',home)
        self.assertIn('R.string.patch_effect_note_regional',mods)
        self.assertIn('val isUb2 = context.packageName == "com.gow3.android.bionic.ub2"',mods)
        self.assertLess(mods.index('Ub2PerformanceOptions(ini,'),mods.index('for (option in options)'))
        self.assertIn('Gow3Ini.write(gow3IniFile(context), mapOf(key to value))',home)
        self.assertIn('iniValues = loadIni(context)',home)
        self.assertIn('Ub2PerformanceOptions(ini, enabled = loaded && !saving, onToggle = ::saveOption)',mods)
        self.assertIn('Gow3Ini.write(config, mapOf(key to value))',mods)
        self.assertIn('gow3port/gow3.ini',mods)
    def test_all_controls_bound_and_off_by_default(self):
        ui=(JAVA/'ui/components/Ub2PerformanceOptions.kt').read_text()
        launch=(ROOT/'scripts/launch_env.py').read_text()
        defaults=(ROOT/'tools/android/config/gow3-default.ini').read_text()
        for key in KEYS:
            self.assertEqual(ui.count('PerformanceOption("'+key+'"'),1)
            self.assertIn(key,launch)
            self.assertIn(key+'=0',defaults)
        self.assertIn('Switch(checked = ini[option.key] == "1"',ui)
        self.assertIn('onToggle(option.key, if (checked) "1" else "0")',ui)
        self.assertIn('Modifier.testTag(option.key)',ui)
    def test_localized_labels(self):
        for folder in ('values','values-pt-rBR','values-zh-rCN'):
            root=ET.parse(MAIN/'res'/folder/'strings.xml').getroot()
            names=[x.get('name') for x in root if x.tag=='string']
            for key in ('patch_effect_note_regional','ub2_performance_title','ub2_performance_note','param_ub2_msaa',
                        'param_desc_ub2_msaa','param_ub2_effect_vrs','param_desc_ub2_effect_vrs',
                        'param_ub2_texture_lod','param_desc_ub2_texture_lod'):
                self.assertEqual(names.count(key),1,(folder,key))
    def test_runtime_reuse_is_restricted(self):
        import importlib.util
        spec=importlib.util.spec_from_file_location('reuse',ROOT/'tools/android/bionic/reuse_ub2_ui_runtime.py')
        module=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertTrue(module.assert_ui_only(module.BASE,['android-launcher/app/build.gradle.kts']))
        self.assertFalse(module.assert_ui_only(module.BASE,['gpu/shim/gow3_copy.cpp']))
        self.assertFalse(module.assert_ui_only('other',['android-launcher/app/build.gradle.kts']))
