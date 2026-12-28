from importlib.util import module_from_spec, spec_from_file_location
from itertools import combinations_with_replacement, product
from pathlib import Path
from random import Random
import unittest

VK = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/renderer_vulkan'
spec = spec_from_file_location('fsr117', VK/'gow113_fsr.py')
fsr = module_from_spec(spec)
spec.loader.exec_module(fsr)


def indexed(a, b):
    i = j = 0
    for _ in range(5):
        yield a[i], b[j]
        if a[i] < b[j]:
            i += 1
        if i == 5:
            return
        if a[i] >= b[j]:
            j += 1


def sliding(a, b):
    for step in range(5):
        yield a[0], b[0]
        if step == 4:
            return
        a = a[1:] if a[0] < b[0] else a[:-1]
        b = b[1:] if a[0] >= b[0] else b[:-1]


class Pyramid117(unittest.TestCase):
    def test_cursor_order(self):
        # Compare even the unused suffix after a near match. In particular
        # the second comparison must use the newly selected first sample.
        cases = list(combinations_with_replacement((0., .000061, .5, 1.), 5))
        for a, b in product(cases, repeat=2):
            self.assertEqual(list(indexed(a, b)), list(sliding(a, b)))
        rng = Random(117)
        for _ in range(4096):
            a, b = (sorted(rng.random() for _ in range(5)) for _ in range(2))
            self.assertEqual(list(indexed(a, b)), list(sliding(a, b)))

    def test_wrong_kernel_same_size(self):
        with self.assertRaisesRegex(ValueError, 'unrecognized shading-change'):
            fsr.transform((0,) * 28059)
