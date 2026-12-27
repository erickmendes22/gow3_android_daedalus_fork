import os
from pathlib import Path
import subprocess
import tempfile
import unittest

SCRIPT = (Path(__file__).resolve().parents[1]/'tools/android/bionic/run-bionic.sh').read_text()
FLAGS = ('GOW60_DISABLE_PORTABLE', 'GOW61_DISABLE_SEARCH', 'GOW62_DISABLE_WORK')


class R108(unittest.TestCase):
    def test_first_use_and_offline(self):
        start = SCRIPT.index('# R106: all persistent')
        end = SCRIPT.index('export GOW2018_FILTER_ALPHA', start)
        with tempfile.TemporaryDirectory() as tmp:
            so = Path(tmp)/'driver.so'
            so.write_bytes(b'turnip')
            for mode in ('720p','540p','fsr720q','fsr720b','fsr720e','fsr720p','fsr1080q','fsr1080p'):
                paths = []
                for action in ('game','precompile','game'):
                    env = dict(os.environ, files=tmp, base=tmp, turnip='custom',
                               GOW3_VULKAN_DRIVER=str(so), action=action, selection=mode,
                               resolution=mode, level='1')
                    env.update(dict.fromkeys(FLAGS,'0'))
                    out = subprocess.check_output(['sh','-eu','-c', SCRIPT[start:end]+'\nenv'],
                                                  text=True,env=env)
                    vals = dict(x.split('=',1) for x in out.splitlines() if '=' in x)
                    paths.append((vals['GOW3_GPU_USER_DIR'], vals['MESA_SHADER_CACHE_DIR']))
                    if action == 'game':
                        self.assertEqual(vals['GOW2018_REQUIRE_PIPELINES'],'1')
                        self.assertEqual(vals['GOW3_ASYNC_SHADERS'],'0')
                        self.assertEqual(vals['GOW3_PARALLEL_WARMUP'],'1')
                        for flag in FLAGS:
                            self.assertEqual(vals[flag],'1')
                    else:
                        self.assertEqual(vals['GOW3_DRIVER_CACHE_LOAD'],'0')
                        self.assertEqual(vals['GOW3_PARALLEL_WARMUP'],'0')
                        for flag in FLAGS:
                            self.assertEqual(vals[flag],'1')
                self.assertEqual(len(set(paths)),1)
