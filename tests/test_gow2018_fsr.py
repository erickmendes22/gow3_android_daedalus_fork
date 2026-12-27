"""Host contracts. The optional local inputs are never uploaded by these tests."""
import contextlib
import io
import os
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET
from scripts import gow2018 as game

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / 'gpu/shadps4/video_core/renderer_vulkan'
BIONIC = ROOT / 'tools/android/bionic/run-bionic.sh'
APP = ROOT / 'android-launcher/app/src/main'
MODES = {'fsr720q': ('480p',854,480,1280,720), 'fsr720p': ('360p',640,360,1280,720),
         'fsr1080q': ('720p',1280,720,1920,1080), 'fsr1080p': ('540p',960,540,1920,1080)}

class Fsr2018(unittest.TestCase):
    def test_profiles(self):
        script=BIONIC.read_text()
        subprocess.run(['sh','-n',BIONIC],check=True)
        setup=script[script.index('resolution=$(setting render_resolution)'):script.index('unset GOW2018_UBWC54')]
        setup+='\nrender57=$resolution\n'+script.split('render57=$resolution\n')[1].split('    echo "GOW57')[0]
        setup+='\nprintf "%s" "$resolution,$GOW3_RENDER_RES,$GOW3_OUTPUT_RES,$GOW3_UPSCALER,$GOW2018_TILES58,$GOW95_SKY_720,$GOW2018_LAYOUT57"'
        values={x.attrib.get('name') for x in ET.parse(APP/'res/values/strings.xml').iter('string')}
        for preset,(mode,w,h,ow,oh) in MODES.items():
            out=subprocess.check_output(['sh','-ec','setting() { echo "$preset"; }\n'+setup],
                env=dict(os.environ,preset=preset),text=True)
            self.assertEqual(out.splitlines()[-1],f'{mode},{w}x{h},{ow}x{oh},fsr3,1,1,1')
            self.assertIn('gow_'+preset,values)
            for path in ('com/gow3/android/data/LaunchParams.kt','ro/cobrabm/fexdroid/SettingsDialog.java'):
                self.assertIn('"'+preset+'"',(APP/'java'/path).read_text())

    def test_surfaces(self):
        with patch.dict(os.environ,GOW2018_FSR='1'):
            for mode,w,h,ow,oh in MODES.values():
                for mirrors in ['auto','540p','360p','288p']:
                    edits=list(game.plan('60',mode,'1','1','sun',mirrors,model='3'))
                    used=set()
                    for addr,before,after in edits:
                        self.assertEqual(len(before),len(after))
                        self.assertTrue(used.isdisjoint(range(addr,addr+len(after))))
                        used.update(range(addr,addr+len(after)))
                    by_addr={addr:after for addr,_,after in edits}
                    self.assertEqual(by_addr[0xcec710],struct.pack('<4I',w,h,w,h))
                    for i in range(4):
                        rw,rh=struct.unpack('<II',by_addr[0x10097e0+32*i])
                        self.assertTrue(0<rw<=w and 0<rh<=h)

    @unittest.skipUnless(os.getenv('GOW2018_GAME') and os.getenv('GOW2018_OUT'),'private prepared files')
    def test_local_eboot(self):
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ,GOW2018_FSR='1'):
            for name in ['boot-linked.bin','eboot.elf']:
                shutil.copyfile(Path(os.environ['GOW2018_OUT'])/name,Path(tmp)/name)
            for mode,w,h,ow,oh in MODES.values():
                for mirrors in ['auto','540p','360p','288p']:
                    with contextlib.redirect_stdout(io.StringIO()):
                        game.build(Path(os.environ['GOW2018_GAME']),Path(tmp),'60',mode,'1','1','sun',mirrors,model='3')
                    self.assertEqual((Path(tmp)/'patches.bin').read_bytes()[:8],b'G3PATCH2')

    def test_history_and_motion(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'fsr'
            subprocess.run(['g++','-std=c++20','-O2','-I',VK,ROOT/'tests/gow2018_fsr.cpp','-o',exe],check=True)
            subprocess.run([exe,tmp],check=True)
            if 'GOW2018_SPV_TEST' in os.environ:
                subprocess.run([exe,os.environ['GOW2018_SPV_TEST'],tmp],check=True)
                self.assertEqual(len(list(Path(tmp).glob('*.spv'))),16)

    def test_partial_tiles(self):
        from test_gow2018_r58 import coords
        for _,w,h,_,_ in MODES.values():
            tx,ty=(w+7)//8,(h+7)//8
            visited=set()
            for x in range(0,tx,8):
                for y in range(0,ty,8):
                    for lane in range(64):
                        dx,dy=coords(lane,ty-y)
                        valid=x+dx<tx and y+dy<ty
                        if lane<9:
                            self.assertTrue(valid)
                        if valid:
                            self.assertNotIn((x+dx,y+dy),visited)
                            visited.add((x+dx,y+dy))
            self.assertEqual(len(visited),tx*ty)
