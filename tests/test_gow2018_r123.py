"""Execute the packaged launch policy and cache transactions without a GPU."""
import fcntl
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from scripts import gow_r73 as cache

SCRIPT = (ROOT/'tools/android/bionic/run-bionic.sh').read_text()
POLICY = (SCRIPT[SCRIPT.index('export GOW3_PRESENT_SOCKET'):SCRIPT.index('export GOW2018_FILTER_ALPHA')]
          + SCRIPT[SCRIPT.index('# R123:'):SCRIPT.index('cd "$base"\necho "Bionic: driver=')] + 'env')
PACKAGE = '0ca356ef3430fd368e886b039832e97c68aebbd5b52cabbebb714fa4eaaaa412'
LIB = '766422e40800bc53ba0e63b451fa63387fa63b04ed60d37329c1e4504a864885'
FLAGS = ('GOW60_DISABLE_PORTABLE','GOW61_DISABLE_SEARCH','GOW62_DISABLE_WORK')


class R73(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        (self.root/'sce_sys').mkdir()
        (self.root/'sce_sys/param.sfo').write_bytes(
            struct.pack('<4sIIIIHHIII',b'\0PSF',1,36,45,1,0,0x204,10,10,0)
            + b'TITLE_ID\0CUSA07408\0')
        legacy = cache.recipes(self.root)
        legacy.mkdir(parents=True)
        for f in ('a.key','a.meta','a.spv','profile.bin','old.bin'):
            (legacy/f).write_bytes(b'recipe')
        self.report = self.root/'result'
        self.report.write_text('status=complete\nloaded=1\ntotal=1\n')

    def launch(self, action='precompile', **changes):
        env = dict(os.environ, base=str(ROOT), game=str(self.root), root106=str(self.root),
                   files=str(self.root), key='test', python=sys.executable, turnip='custom',
                   profile59='1', driver_key=PACKAGE, identity='custom-'+PACKAGE+'-'+LIB+'  path',
                   level='0', selection='720p', action=action, GOW2018_HDR_PIPELINE='1',
                   GOW74_DISABLE='0', GOW109_CACHE='1')
        env.update(dict.fromkeys(FLAGS,'0'))
        env.update(changes)
        lines = subprocess.check_output(['sh','-eu','-c',POLICY],env=env,text=True)
        return dict(s.split('=',1) for s in lines.splitlines() if '=' in s)

    def stage(self, title=cache.TITLE):
        env = self.launch()
        for key in (*FLAGS, 'GOW109_CACHE','GOW74_DISABLE'):
            self.assertNotIn(key,env)
        self.assertEqual((env['GOW3_DRIVER_CACHE_LOAD'],env['GOW3_GPU_COMPILER_WORKERS'],
                          env['GOW3_PARALLEL_WARMUP']),('0','1','0'))
        d = Path(env['GOW123_ROOT'])
        files = cache.recipes(d, title)
        self.assertFalse((files/'old.bin').exists())
        self.assertFalse((files/'driver-v1').exists())
        p = files/'driver-v1/device/0.bin'
        p.parent.mkdir(parents=True)
        p.write_bytes(struct.pack('<4I16sQQ4I16s',0x31434447,1,2,3,b'u',33,0,32,1,1,2,b'u')+b'x')
        (d/'saved').touch()
        return d

    def publish(self):
        d = self.stage()
        cache.promote(d,self.report)
        return d

    def test_hot_and_new_recipes(self):
        self.assertNotIn('GOW123_ROOT', self.launch('game'))
        d = self.publish()
        game = self.launch('game')
        for k in (*FLAGS,'GOW123_RESTORE','GOW3_DRIVER_CACHE_LOAD','GOW2018_REQUIRE_PIPELINES'):
            self.assertEqual(game[k],'1')
        self.assertEqual(game['GOW3_ASYNC_SHADERS'],'0')
        self.assertEqual(game['GOW123_ROOT'],str(d))
        (d/'booting').unlink()
        (cache.recipes(d)/'b.key').write_bytes(b'new')
        self.assertTrue((cache.recipes(self.stage())/'b.key').is_file())

    def test_nested_companion138(self):
        key = "bf50eb4269a6a2d08f301a90ce988382068e801fd50e65ff49068e7ded982fe0"
        lib = "8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f"
        setup=SCRIPT[SCRIPT.index('    driver_dir=${custom%/*}'):SCRIPT.index('    if grep -aFq',SCRIPT.index('    driver_dir=${custom%/*}'))]
        for sub in ('','install/'):
            found=subprocess.check_output(['sh','-eu','-c',setup+'echo "$driver_key"'],
                env=dict(custom=f'/gpu-drivers/{key}/{sub}libvulkan_freedreno.so'),text=True).strip()
            self.assertEqual(found,key)
        cfg=dict(driver_key=key,identity=f'custom-{key}-{lib}  path-gow131-ubo2')
        self.assertEqual(self.launch('game',**cfg)['GOW137_ORDERED'],'1')
        self.assertEqual(self.launch(**cfg)['GOW2018_IR3_83'],'1')
        for delta in (dict(identity=f'custom-{key}-{LIB}  path'),dict(level='1'),dict(level='2'),dict(selection='540p')):
            self.assertNotIn('GOW137_ORDERED',self.launch('game',**(cfg|delta)))

    def test_companion135(self):
        package = '1eca44a476b99fac62eaa96a7122479d845922bed57c23509fa0521e4c81b1ed'
        library = '8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f'
        profile = dict(driver_key=package, identity=f'custom-{package}-{library}  path-gow131-ubo2',
                       GOW2018_IR3_83='stale')
        offline = self.launch(**profile)
        self.assertEqual(offline['GOW2018_IR3_83'], '1')
        self.assertEqual(offline['GOW3_GPU_COMPILER_WORKERS'], '1')
        self.assertFalse(any(k in offline for k in FLAGS))
        self.assertNotIn('GOW2018_IR3_83', self.launch(GOW2018_IR3_83='stale'))
        for change in (dict(level='1'),dict(level='2'),dict(selection='540p'),
                       dict(identity=f'custom-{package}-{LIB}  path'),dict(profile59='0')):
            env = self.launch(**(profile | change))
            self.assertNotIn('GOW2018_IR3_83',env)
            self.assertNotIn('GOW123_ROOT',env)
        game = self.launch('game', **profile)
        self.assertNotIn('GOW2018_IR3_83',game)
        self.assertTrue(all(game[k]=='1' for k in FLAGS))

    def test_live_ordered_and_incremental137(self):
        package = '1eca44a476b99fac62eaa96a7122479d845922bed57c23509fa0521e4c81b1ed'
        library = '8253395062fa4af49591a5deaa4a89359ec68cb614dfcc901c7e25136773004f'
        profile = dict(driver_key=package, identity=f'custom-{package}-{library}  path-gow131-ubo2',
                       selection='gsr720q')
        for preset in ('gsr720q','gsr720b','gsr720e','gsr720p'):
            env = self.launch(**(profile | dict(selection=preset)))
            self.assertEqual(env['GOW2018_IR3_83'], '1')
            self.assertNotIn('GOW137_ORDERED',env)
        game = self.launch('game',**profile)
        self.assertEqual(game['GOW137_ORDERED'],'1')
        self.assertEqual(game['GOW2018_REQUIRE_PIPELINES'],'1')
        self.assertNotIn('GOW2018_IR3_83',game)
        for level in ('1','2'):
            self.assertNotIn('GOW137_ORDERED',self.launch('game',level=level,**profile))
        # Each preset gets its own root106 in the launcher. This fixture uses
        # one root for all calls, and tests the verified-copy path within it.
        donor = self.publish()
        env = self.launch(**profile)
        self.assertEqual(env['GOW3_DRIVER_CACHE_LOAD'],'1')
        dest = Path(env['GOW123_ROOT'])
        self.assertEqual(cache.slot(dest),cache.slot(donor))
        self.assertTrue((dest/'seed137').exists())

    def test_no_recipes_runs_builtin_path(self):
        (cache.recipes(self.root)/'a.key').unlink()
        env=self.launch()
        self.assertNotIn('GOW123_ROOT',env)
        self.assertEqual(env['GOW3_PRECOMPILE_ONLY'],'1')
        self.assertFalse(list(self.root.glob('r73/*/gen-*')))

    def test_eu_cache_isolation(self):
        from test_gow2018_regions import metadata
        us = self.publish()
        title = 'CUSA07410'
        metadata(self.root, title, '01.36')
        self.assertNotIn('GOW123_ROOT', self.launch('game'))
        donor = cache.recipes(self.root, title)
        donor.mkdir(parents=True)
        (donor/'eu.key').write_bytes(b'EU')
        (donor/'profile.bin').write_bytes(b'profile')
        eu = self.stage(title)
        self.assertNotEqual(eu.parent, us.parent)
        self.assertFalse((cache.recipes(eu, title)/'a.key').exists())
        self.assertEqual((cache.recipes(eu, title)/'eu.key').read_bytes(), b'EU')
        cache.promote(eu, self.report)
        self.assertEqual(self.launch('game')['GOW123_ROOT'], str(eu))
        metadata(self.root, title, '01.35')
        self.assertNotIn('GOW123_ROOT', self.launch('game'))
        metadata(self.root, 'CUSA07408', '01.35')
        self.assertEqual(self.launch('game')['GOW123_ROOT'], str(us))

    def test_fallback(self):
        for opts in [dict(identity='wrong'),dict(driver_key='other'),dict(level='1'),
                     dict(level='2'),dict(selection='fsr'),dict(turnip='system'),dict(profile59='0')]:
            env = self.launch(**opts)
            self.assertNotIn('GOW123_ROOT',env)
            self.assertTrue(all(env[k]=='1' for k in FLAGS))
        (self.root/'sce_sys/param.sfo').unlink()
        self.assertNotIn('GOW123_ROOT',self.launch())

    def test_failed_boot(self):
        a,b = self.publish(),self.publish()
        self.assertEqual(self.launch('game')['GOW123_ROOT'],str(b))
        self.assertEqual(self.launch('game')['GOW123_ROOT'],str(a))

    def test_corrupt(self):
        a,b = self.publish(),self.publish()
        p = cache.recipes(b)/'driver-v1/device/0.bin'
        p.write_bytes(p.read_bytes()[:-1]+b'y')
        self.assertEqual(cache.current(b.parent),a)

    def test_partial_cancel_and_orphan(self):
        a,b = self.publish(),self.stage()
        with patch.dict(os.environ,GOW111_CANCEL=str(self.report)):
            with self.assertRaises(SystemExit):
                cache.promote(b,self.report)
        c = self.stage()
        self.assertFalse(b.exists())
        self.report.write_text('status=partial\ntotal=1\nloaded=0\n')
        with self.assertRaises(ValueError):
            cache.promote(c,self.report)
        self.assertEqual(cache.current(c.parent),a)

    def test_mismatched_uuid(self):
        b = self.stage()
        p = cache.recipes(b)/'driver-v1/device/0.bin'
        p.write_bytes(p.read_bytes()[:64]+b'x'*17)
        with self.assertRaises(ValueError):
            cache.promote(b,self.report)

    def test_busy(self):
        with (self.root/'r73.lock').open('a') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX)
            with self.assertRaises(subprocess.CalledProcessError):
                self.launch()


if __name__ == '__main__':
    unittest.main()
