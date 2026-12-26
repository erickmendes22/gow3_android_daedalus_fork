"""Check tile ownership, including inactive threads on the last group row."""
import unittest
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def coords(lane, tail):
    if tail == 2:
        return lane % 8, lane // 8
    bit = (lane % 16) * 2
    quadrant = (lane >> 4) & 1
    return (4 * (quadrant ^ (lane >> 5)) + ((3959050260 >> bit) & 3),
            4 * quadrant + ((4198580655 >> bit) & 3))


class R58(unittest.TestCase):
    def test_coverage(self):
        for width, height in [(120, 68), (128, 72), (160, 90)]:
            seen = set()
            for y in range(0, height, 8):
                for x in range(0, width, 8):
                    for lane in range(64):
                        dx, dy = coords(lane, height-y)
                        if lane < 9:
                            self.assertLess(y+dy, height)
                        if y+dy < height:
                            self.assertNotIn((x+dx, y+dy), seen)
                            seen.add((x+dx, y+dy))
            self.assertEqual(len(seen), width*height)
        self.assertEqual([i for i in range(9) if coords(i, 8)[1] >= 2], [0, 1, 2, 3])

    def test_guards(self):
        with tempfile.TemporaryDirectory() as path:
            exe = Path(path)/'guard'
            subprocess.run(['g++','-std=c++20','-I',str(ROOT),'-x','c++','-','-o',str(exe)],
                           text=True,check=True,input=r"""
#include <cassert>
#include "gpu/shadps4/video_core/renderer_vulkan/gow57_schedule.h"
int main(){
    unsetenv("GOW2018_TILES58");
    assert(!Gow57::tiles58(0x417fd8da));
    setenv("GOW2018_TILES58","1",1);
    assert(Gow57::tiles58(0x417fd8da));
    assert(!Gow57::tiles58(0x417fd8db));
    std::vector<uint32_t> unknown(4799);
    unknown[3]=752;
    const auto copy=unknown;
    Gow57::prepare(unknown,0x417fd8da);
    assert(unknown==copy);
}
""")
            subprocess.run([exe],check=True)
