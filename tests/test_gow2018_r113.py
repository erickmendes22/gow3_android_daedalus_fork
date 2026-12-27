import importlib.util
from pathlib import Path
import unittest

VK = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/renderer_vulkan'
spec = importlib.util.spec_from_file_location('fsr113',VK/'gow113_fsr.py')
fsr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(fsr)


class Shader113(unittest.TestCase):
    def test_sdk_drift(self):
        with self.assertRaises(ValueError):
            fsr.generate(b'',self.fail)
        with self.assertRaises(ValueError):
            list(fsr.decode([0]*6))

    def test_reduction(self):
        from itertools import product
        for reverse in (True, False):
            wins = (lambda v,n:v>n) if reverse else (lambda v,n:v<n)
            other = min if reverse else max
            for samples in product((0.,0.5,1.),repeat=5):
                for mask in (0,3,9,15):
                    a = b = (samples[0],0,samples[0])
                    for i,v in enumerate(samples[1:],1):
                        valid = bool(mask & (1<<(i-1)))
                        if valid and wins(v,a[0]):
                            a = (v,i,other(a[2],v))
                        candidate = (v,i,other(b[2],v))
                        b = candidate if valid and wins(v,b[0]) else b
                    self.assertEqual(a,b)

    def test_signature(self):
        self.assertEqual(fsr.signature([0]),12638153115695167455)
