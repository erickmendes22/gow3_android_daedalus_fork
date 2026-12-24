import importlib.util
import itertools
from pathlib import Path
import struct
import unittest

def load():
    path = Path(__file__).resolve().parents[1] / 'scripts/gow2018.py'
    spec = importlib.util.spec_from_file_location('surface_plan', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

class SurfaceTest(unittest.TestCase):
    def test_fixed_pairs(self):
        plan = load().plan
        for fps, res, low, fog, shadows in itertools.product(
                ('30','60'), ('native','720p','540p','360p'), '01', '01', ('all','sun','off')):
            writes = sorted(plan(fps, res, low, fog, shadows))
            for left, right in zip(writes, writes[1:]):
                self.assertLessEqual(left[0] + len(left[2]), right[0])
            pairs = [row for row in writes if 0x1009460 <= row[0] < 0x1009c80]
            self.assertEqual(pairs, [(0x10097e0 + 32*i, struct.pack('<II',1920,1080),
                                      struct.pack('<II',1280,720)) for i in range(4)]
                             if res == '720p' else [])

    def test_expanded_pairs(self):
        import re
        root = Path(__file__).resolve().parents[1] / 'tools/android/bionic'
        def pairs(version):
            patch = (root / ('gow2018-r%d.patch' % version)).read_text()
            added = '\n'.join(line for line in patch.splitlines() if line.startswith('+'))
            return set(re.findall(r'ps_hash == 0x(\w+) && vs_hash == 0x(\w+)', added))
        extra = pairs(56)
        self.assertEqual(len(extra),181)
        if (root/'gow2018-r55.patch').exists():
            self.assertTrue(extra.isdisjoint(pairs(55)))
        excluded = set('d4eee789 c34f87d7 3b5bb927 ad7f16ea f50915d7 9775f639 c313f335 aeb06794 e0e41f5d 22304504 4d59bde3 f2da155f'.split())
        self.assertTrue(excluded.isdisjoint(ps for ps, vs in extra))
