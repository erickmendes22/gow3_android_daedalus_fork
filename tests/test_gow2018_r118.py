from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT/'gpu/shadps4/video_core/renderer_vulkan'


class Memory118(unittest.TestCase):
    def test_pressure_and_fault_windows(self):
        delta = (ROOT/'tools/android/bionic/gow2018-r57.patch').read_text()
        loop = delta.split('// Aligned 1 MiB and 512 KiB windows cover whole words.')[1].split('                     } else {')[0]
        loop = '\n'.join(line[1:] for line in loop.splitlines() if line.startswith('+'))
        self.assertIn('IncludeUnmarkedWord', loop)
        program = r"""
#include "gow116_memory.h"
#include <cassert>
#include <random>
#include <array>
struct Bits {
    std::array<std::uint64_t, 16> data{};
    void IncludeUnmarkedWord(unsigned page,const Bits& a,const Bits& b) {
        const unsigned w=page/64;
        data[w]|=~(a.data[w]|b.data[w]);
    }
};
int main() {
    setenv("GOW109_SURFACES","1",1);
    unsetenv("GOW118_LEGACY_GC");
    using namespace Gow118;
    assert(!tight(false, 0, 0));
    assert(!tight(false, 749, 800));
    assert(tight(false, 750, 800));
    assert(tight(true, 700, 800));
    assert(!tight(true, 699, 800));
    assert(floor_blocks(true,32)==12 && floor_blocks(false,32)==2);
    assert(floor_blocks(true,6)==6);
    Gow116::Recent recent;
    for (unsigned t=100;t<110;++t)
        recent.cutoff(t,100*t,100*t,0,800);
    assert(recent.cutoff(109,10900,10900,690,800)==10100);
    assert(recent.cutoff(109,10900,10900,710,800)==10600);
    assert(recent.cutoff(109,10900,10900,760,800)==10900);
    std::mt19937_64 rand(118);
    const unsigned TRACKER_BYTES_PER_PAGE=4096;
    for (unsigned window : {524288u,1048576u}) {
        for (unsigned test=0;test<50000;++test) {
            Bits cpu, gpu, writeable;
            for(auto b:{&cpu,&gpu,&writeable}) for(auto& word:b->data) word=rand();
            Bits expected=cpu;
            const unsigned pages=window/TRACKER_BYTES_PER_PAGE;
            const unsigned first=(test%1024)/pages*pages;
            for(unsigned p=first;p<first+pages;++p) {
                const auto mask=1ULL<<(p%64);
                if (!((gpu.data[p/64]|writeable.data[p/64])&mask))
                    expected.data[p/64]|=mask;
            }
""" + loop + r"""
            assert(cpu.data==expected.data);
        }
    }
}
"""
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d)/'mem'
            subprocess.run(['g++','-std=c++20','-O2','-I',VK,'-x','c++','-','-o',exe],
                           text=True,input=program,check=True)
            subprocess.run([exe],check=True)
