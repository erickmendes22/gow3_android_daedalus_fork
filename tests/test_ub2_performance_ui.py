"""Check the compact active patch list and retired transparent VRS."""
import unittest
from pathlib import Path
import xml.etree.ElementTree as ET
ROOT=Path(__file__).resolve().parents[1]
MAIN=ROOT/'android-launcher/app/src/main'
JAVA=MAIN/'java/com/gow3/android'
KEYS=('patch_msaa_1x','ub2_texture_lod')

class ActivePerformanceMenu(unittest.TestCase):
    def test_active_routes_and_persistence(self):
        launcher=(JAVA/'ui/LauncherScreen.kt').read_text()
        self.assertIn('LauncherTab.HOME -> HomeScreen(',launcher)
        self.assertIn('LauncherTab.MODS -> ModsScreen()',launcher)
        home=(JAVA/'feature/home/HomeScreen.kt').read_text()
        mods=(JAVA/'feature/mods/ModsScreen.kt').read_text()
        self.assertNotIn('Ub2PerformanceOptions(',home)
        self.assertNotIn('Ub2PerformanceOptions',mods)
        self.assertNotIn('ub2_performance_title',mods)
        self.assertIn('R.string.patch_effect_note_regional',mods)
        self.assertIn('val isUb2 = context.packageName == "com.gow3.android.bionic.ub2"',mods)
        self.assertIn('for (option in if (isUb2) options + ub2Options else options)',mods)
        self.assertIn('Gow3Ini.write(config, mapOf(key to value))',mods)
        self.assertIn('Gow3Ini.write(gow3IniFile(context), mapOf(key to value))',home)
        self.assertIn('iniValues = loadIni(context)',home)
        self.assertIn('Gow3Ini.read(File(config.parentFile, "gow3.default.ini")) + Gow3Ini.read(config)',mods)
        self.assertIn('Modifier.testTag(option.key)',mods)
        self.assertIn('enabled = loaded && !saving',mods)
        self.assertIn('gow3port/gow3.ini',mods)
    def test_controls_and_retired_option(self):
        mods=(JAVA/'feature/mods/ModsScreen.kt').read_text()
        launch=(ROOT/'scripts/launch_env.py').read_text()
        defaults=(ROOT/'tools/android/config/gow3-default.ini').read_text()
        params=(JAVA/'data/LaunchParams.kt').read_text()
        for key in KEYS:
            self.assertEqual(mods.count('PatchOption("'+key+'"'),1)
            self.assertIn(key,launch)
            self.assertIn(key+'=0',defaults)
        for text in (mods,params,defaults):
            self.assertNotIn('ub2_effect_vrs',text)
        self.assertIn("updates['GOW3_UB2_EFFECT_VRS']='0'",launch)
        self.assertNotIn("ini.get('ub2_effect_vrs')",launch)
        self.assertIn('onCheckedChange = { checked -> saveOption(option.key, if (checked) "1" else "0") }',mods)
        gpu=ROOT/'gpu/shadps4/video_core/renderer_vulkan'
        for file in ('vk_graphics_pipeline.cpp','vk_graphics_pipeline.h','vk_rasterizer.cpp'):
            source=(gpu/file).read_text()
            self.assertNotIn('IsUb2VrsEffects',source)
            self.assertNotIn('ub2_vrs_effects',source)
            self.assertNotIn('GOW3_UB2_EFFECT_VRS',source)
        self.assertIn('if (key.blend_controls[0].enable) ub2_vrs_reject |= 1u << 7;', (gpu/'vk_graphics_pipeline.cpp').read_text())
    def test_localized_labels(self):
        for folder in ('values','values-pt-rBR','values-zh-rCN'):
            root=ET.parse(MAIN/'res'/folder/'strings.xml').getroot()
            names={x.get('name'):x.text for x in root if x.tag=='string'}
            self.assertEqual(names['param_ub2_msaa'],'MSAA 1x')
            for key in ('patch_effect_note_regional','param_ub2_texture_lod',
                        'param_desc_ub2_msaa','param_desc_ub2_texture_lod'):
                self.assertIn(key,names)
            for key in ('param_ub2_effect_vrs','param_desc_ub2_effect_vrs',
                        'ub2_performance_title','ub2_performance_note'):
                self.assertNotIn(key,names)
    def test_runtime_reuse_is_restricted(self):
        import importlib.util
        spec=importlib.util.spec_from_file_location('reuse',ROOT/'tools/android/bionic/reuse_ub2_ui_runtime.py')
        module=importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        self.assertTrue(module.assert_ui_only(module.BASE,['android-launcher/app/build.gradle.kts']))
        self.assertFalse(module.assert_ui_only(module.BASE,['gpu/shim/gow3_copy.cpp']))
        self.assertFalse(module.assert_ui_only('other',['android-launcher/app/build.gradle.kts']))
