from pathlib import Path
import subprocess, tempfile, unittest

ROOT = Path(__file__).resolve().parents[1]
RUN = (ROOT / 'tools/android/bionic/run-bionic.sh').read_text()

class Release(unittest.TestCase):
    def test_driver_policy(self):
        policy = RUN[RUN.index('turnip=${GOW3_BIONIC_DRIVER'):RUN.index('unset VK_DRIVER_FILES')]
        for chip in ('0x06030500','0x07030001','0x43050b00','0x44050000','','0x00000000','mali','xclipse'):
            for choice in ('auto','adreno7xx','gen8','system','custom'):
                expect = choice if choice in ('system','custom') else (
                    'gen8' if chip.startswith('0x') and int(chip,16) else 'system')
                result = subprocess.check_output(['sh','-ec',policy+'echo "$turnip"'],
                    env={'chip':chip,'GOW3_BIONIC_DRIVER':choice},text=True)
                self.assertEqual(result.strip(), expect)
        self.assertNotIn('$(setting gow2018_selective_vrs55)', RUN)
        self.assertNotIn('GOW2018_SELECTIVE_VRS55=1', RUN)
    def test_gsr2(self):
        logic = RUN[RUN.index('resolution=$(setting render_resolution)'):RUN.index('unset GOW2018_UBWC54')]
        with tempfile.TemporaryDirectory() as temp:
            exe = Path(temp)/'profiles'
            subprocess.run(['g++','-x','c++','-std=c++20','-I',str(ROOT),'-o',str(exe),'-'],check=True,input="""
#include "gpu/shadps4/video_core/renderer_vulkan/gow2018_fsr.h"
#include <cstdio>
#include <cassert>
int main(int argc,char** argv) {
    Gow2018::Profile p{};
    assert(sscanf(argv[1],"%ux%u",&p.w,&p.h)==2);
    assert(sscanf(argv[2],"%ux%u",&p.ow,&p.oh)==2);
    assert(p.valid());
    assert(Gow2018::fuse110(p,2,2,2,1,true,(p.w+7)/8,(p.h+7)/8,1));
    assert(p.scale()[0]==-0.5f*p.w && p.scale()[1]==0.5f*p.h);
    assert(p.ow!=1920 || (p.phases()==(p.w==1280 ? 18:32) && (p.oh+7)/8==135));
    assert(p.materialBias()<0);
}
""",text=True)
            for mode,src,dst in [('1080q','1280x720','1920x1080'),('1080p','960x540','1920x1080'),
                                 ('720q','960x540','1280x720'),('720p','640x360','1280x720')]:
                for prefix in ('gsr','fsr'):
                    cmd='setting(){ echo "$mode"; }\n'+logic+'echo "$GOW2018_GSR2 $GOW3_RENDER_RES $GOW3_OUTPUT_RES ${GOW3_SCREEN_W}x${GOW3_SCREEN_H} $selection"'
                    row=subprocess.check_output(['sh','-ec',cmd],text=True,
                        env={'mode':prefix+mode,'GOW3_ANDROID_PORT':'1'}).splitlines()[-1].split()
                    self.assertEqual(row,['1',src,dst,dst,'gsr'+mode])
                    subprocess.run([str(exe),row[1],row[2]],check=True)
