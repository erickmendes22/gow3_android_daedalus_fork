"""GOW2018 temporal presets, derived image layouts and Vulkan shader interfaces."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
ANDROID = ROOT/'android-launcher/app/src/main'
BIONIC = ROOT/'tools/android/bionic'
SRC = ROOT/'gpu/shadps4/video_core'
SHADERS = SRC/'host_shaders/gsr2'
PRESETS = {'q':(960,540), 'b':(854,480), 'e':(754,424), 'p':(640,360)}


def launch(selection):
    src = (BIONIC/'run-bionic.sh').read_text()
    block = src[src.index('resolution=$(setting render_resolution)'):src.index('unset GOW2018_UBWC54')]
    block += src[src.index('    render57=$resolution'):src.index('    echo "GOW57')]
    block += 'echo "$selection $resolution ${GOW3_RENDER_RES:-off} ${GOW3_OUTPUT_RES:-off} ${GOW2018_GSR2:-0} ${GOW129_VIEWPORT:-off} ${GOW2018_LAYOUT57:-0} ${GOW95_SKY_720:-0} ${GOW2018_TILES58:-0}"'
    result = subprocess.check_output(['sh','-eu','-c','setting() { echo "$preset"; }\n'+block],
        text=True,env=dict(os.environ,preset=selection,GOW2018_GSR2='stale',GOW129_VIEWPORT='stale'))
    return result.splitlines()[-1].split()


class Temporal129(unittest.TestCase):
    def test_presets(self):
        strings = {s.attrib['name']:s.text for s in ET.parse(ANDROID/'res/values/strings.xml').iter('string')}
        common = (ANDROID/'java/ro/cobrabm/fexdroid/Resolution2018.java').read_text()
        for code,(w,h) in PRESETS.items():
            for backend in ('fsr','gsr'):
                name = backend+'720'+code
                self.assertEqual(launch(name),[name,f'{h}p',f'{w}x{h}','1280x720',
                    str(int(backend=='gsr')),f'{w}x{h}','1','1','1'])
                if backend=='fsr' or code in ('b','e'):
                    self.assertNotIn('gow_'+name,strings)
                    continue
                self.assertEqual(strings['gow_'+name], {'q':'Ultra Quality','p':'Performance'}[code])
                for path in ('com/gow3/android/feature/home/LaunchParameters.kt','ro/cobrabm/fexdroid/SettingsDialog.java'):
                    screen=(ANDROID/'java'/path).read_text()
                    self.assertIn('Resolution2018.presets(',screen)
                    self.assertNotIn('gow2018_ubo',screen)
                self.assertIn('R.string.gow_'+name,common)
        for key,size in [('gsr1080q','1280x720'),('gsr1080p','960x540')]:
            self.assertIn('R.string.gow_'+key,common)
            self.assertEqual(launch(key)[2:5],[size,'1920x1080','1'])
            self.assertEqual(strings['gow_'+key], 'Quality' if key.endswith('q') else 'Performance')
        for key in ('752x424','754x424','424p'):
            self.assertEqual(launch(key),launch('fsr720e'))
        self.assertEqual(launch('854x480'),launch('fsr720b'))
        for mode,size in [('540p','960x540'),('360p','640x360')]:
            self.assertEqual(launch(mode),[mode,mode,'off','off','0',size,'1','1','1'])

    def test_layout(self):
        # Compile the actual predicate after applying the two overlay fragments.
        first = (BIONIC/'gow2018-r57.patch').read_text().split('+static bool AcceptLayout57',1)[1].split('\n+}',1)[0]
        fn = 'static bool AcceptLayout57'+first.replace('\n+','\n')+'\n}'
        lines = (BIONIC/'gow2018-r86.patch').read_text().split('@@ -35,7 ',1)[1].split('\n@@',1)[0].splitlines()[1:]
        old,new = ['\n'.join(line[1:] for line in lines if line.startswith(c)) for c in ('-','+')]
        self.assertIn(old,fn)
        code = r"""
#include <atomic>
#include <cstdlib>
#include <initializer_list>
#include <cassert>
#include <cstdio>
struct Size { unsigned width,height; bool operator==(const Size&) const=default; };
struct ImageInfo {
    unsigned guest_address=0,guest_size=1,pitch=1024,tile_mode=1;
    Size size{};
    struct { unsigned levels=1,layers=1; } resources;
    struct { bool is_block=false,is_depth=false; } props;
};
""" + fn.replace(old,new) + r"""
int main() {
    setenv("GOW2018_LAYOUT57","1",1);
    setenv("GOW109_SURFACES","1",1);
    for (Size s : {Size{854,480},Size{754,424},Size{640,360},Size{960,540}}) {
        for (unsigned d : {1,2,4,8}) for(unsigned r : {0u,d-1}) {
            ImageInfo a;
            a.size={(s.width+r)/d,(s.height+r)/d};
            auto b=a;
            assert(AcceptLayout57(a,b));
            b.pitch+=16;
            assert(!AcceptLayout57(a,b));
            b=a;
            b.tile_mode++;
            assert(!AcceptLayout57(a,b));
            b.props.is_depth=true;
            assert(AcceptLayout57(a,b));
        }
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'layout'
            subprocess.run(['c++','-std=c++20','-x','c++','-','-o',exe],input=code,text=True,check=True)
            subprocess.run([exe],stderr=subprocess.PIPE,check=True)

    def test_bindings(self):
        for stage in ('convert','upscale'):
            text=(SHADERS/f'sgsr2_{stage}.comp').read_text()
            self.assertEqual(sorted(re.findall(r'layout\(binding = (\d+)',text)),list('01234'))
            self.assertIn('greaterThanEqual(gl_GlobalInvocationID.xy',text)
            self.assertIn('layout(push_constant, std430)',text)
        src=(SRC/'renderer_vulkan/gow129_record.inc').read_text()
        self.assertLess(src.index('pass(0,'),src.index('pass(1,'))
        self.assertLess(src.index('pass(1,'),src.index('g.previous^=1'))

    def test_vulkan_modules(self):
        tool = shutil.which('glslangValidator') or shutil.which('glslang')
        if not tool:
            self.skipTest('glslang not installed')
        with tempfile.TemporaryDirectory() as tmp:
            for stage in ('convert','upscale'):
                spv = Path(tmp)/(stage+'.spv')
                subprocess.run([tool,'--target-env','vulkan1.3','-o',spv,
                                SHADERS/f'sgsr2_{stage}.comp'],check=True)
                if shutil.which('spirv-val'):
                    subprocess.run(['spirv-val','--target-env','vulkan1.3',spv],check=True)
