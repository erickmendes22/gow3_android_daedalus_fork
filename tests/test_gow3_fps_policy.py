"""One Android FPS selection and hardware-independent engine timing."""
import importlib.util
import pathlib
import unittest
ROOT=pathlib.Path(__file__).resolve().parents[1]
spec=importlib.util.spec_from_file_location('android_fps',ROOT/'scripts/android_fps.py')
fps=importlib.util.module_from_spec(spec)
spec.loader.exec_module(fps)
class FPSPolicy(unittest.TestCase):
    def test_all_targets_and_conflicting_legacy_values(self):
        for target in fps.TARGETS:
            for old_engine in ('60','120','240'):
                c=fps.settings({'fps_limit':target,'engine_fps':old_engine,'vsync':'1'})
                engine=max(60,int(target))
                self.assertEqual(c,{'fps_limit':target,'engine_fps':str(engine),'vsync':'0'})
                names=[f'Frame Rate Patch - {engine} FPS'] if engine>60 else []
                for refresh in (48,60,90,120,144,165,240):
                    vblank,env=fps.timing(c,names,True)
                    self.assertEqual(vblank,engine,refresh)
                    self.assertEqual(env['GOW3_ENGINE_FPS'],str(engine))
                    self.assertEqual(env['GOW3_FPS_TARGET'],target)
                    self.assertEqual(env['GOW3_FPS_LIMIT'],'30' if target=='30' else '0')
                    self.assertEqual(env['GOW3_VSYNC'],'0')
    def test_legacy_migration_and_regional_gate(self):
        self.assertEqual(fps.selected({'fps_limit':'0','engine_fps':'120'}),'120')
        self.assertEqual(fps.selected({'fps_limit':'0','engine_fps':'240'}),'240')
        self.assertEqual(fps.selected({'fps_limit':'45'}),'60')
        with self.assertRaisesRegex(ValueError,'240 FPS'):
            fps.timing(fps.settings({'fps_limit':'240'}),['Frame Rate Patch - 120 FPS'],True)
    def test_both_runtime_plans_and_menus(self):
        for p in ('scripts/launch_env.py','tools/android/bionic/release_mali/launch_env.py'):
            s=(ROOT/p).read_text()
            self.assertIn("fps_config = android_fps.settings(old_ini)",s)
            self.assertIn("graphics['engine_fps'] = fps_config['engine_fps']",s)
            self.assertIn("vblank, fps_env = android_fps.timing(fps_config, names, regional)",s)
        j=ROOT/'android-launcher/app/src/main/java'
        popup=(j/'com/gow3/android/feature/home/HomePopups.kt').read_text()
        dialog=(j/'ro/cobrabm/fexdroid/SettingsDialog.java').read_text()
        self.assertIn('HomePopupKind.FPS -> FpsSelection.settings(fps)',popup)
        self.assertNotIn('R.string.popup_engine_fps',popup)
        self.assertNotIn('var vsync by',popup)
        self.assertIn('changed.putAll(FpsSelection.settings(',dialog)
        for p in ('gow3present.c','gow3present_mali.c'):
            native=(ROOT/'tools/android/bionic/present'/p).read_text()
            self.assertIn('send_release(generation, index, frame, acquire_fd);',native)
            self.assertIn('ctx->pacing_epoch = gow3_pacing_submit(&S.pacing)',native)
            self.assertIn('gow3_pacing_complete(&S.pacing, ctx->pacing_epoch)',native)
if __name__=='__main__': unittest.main()
