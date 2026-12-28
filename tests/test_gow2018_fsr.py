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
MODES = {'fsr720q': ('540p',960,540,1280,720), 'fsr720b': ('480p',854,480,1280,720),'fsr720e': ('424p',754,424,1280,720), 'fsr720p': ('360p',640,360,1280,720),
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
            for path in ('com/gow3/android/feature/home/LaunchParameters.kt','ro/cobrabm/fexdroid/SettingsDialog.java'):
                self.assertIn('R.string.gow_'+preset,(APP/'java'/path).read_text())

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
                self.assertEqual(len(list(Path(tmp).glob('*.spv'))),30)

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

    def test_decode_spirv(self):
        # Execute the numeric instructions of the exact input conversion
        # module. This is not a substitute for a Vulkan/FSR dispatch.
        import random
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'decode'
            subprocess.run(['g++','-std=c++20','-I',VK,ROOT/'tests/gow2018_fsr.cpp','-o',exe],check=True)
            subprocess.run([exe,tmp],check=True)
            rng=random.Random(2018)
            palette=[(0,0,0),(1,0,0),(0,1,0),(0,0,1),(1,1,1)]
            palette.extend(tuple(rng.random() for _ in range(3)) for _ in range(1000))
            for _,w,h,_,_ in MODES.values():
                for kind in ('decode','fused','native'):
                    import shutil
                    if shutil.which('spirv-val'):
                        subprocess.run(['spirv-val','--target-env','vulkan1.1',Path(tmp)/f'{kind}{w}.spv'],check=True)
                    raw=(Path(tmp)/f'{kind}{w}.spv').read_bytes()
                    words=struct.unpack(f'<{len(raw)//4}I',raw)
                    ops=[]
                    i=5
                    while i<len(words):
                        n,op=words[i]>>16,words[i]&65535
                        self.assertTrue(n and i+n<=len(words))
                        ops.append((op,words[i+1:i+n]))
                        i+=n
                    if kind=='native':
                        self.assertEqual({a[2] for op,a in ops if op==71 and a[1]==33},{1,5})
                        self.assertEqual(sum(op==95 for op,a in ops),1)
                        self.assertEqual(sum(op==99 for op,a in ops),1)
                        self.assertFalse(any(op in (224,225) for op,a in ops))
                        self.assertEqual([a[2] for op,a in ops if op==43 and a[1] in (20,21)],[w,h])
                    def evaluate(pixel):
                        v={}
                        stores=[]
                        for op,a in ops:
                            if op==43 and a[0]==10:
                                v[a[1]]=struct.unpack('<f',struct.pack('<I',a[2]))[0]
                            elif op==95: v[a[1]]=pixel
                            elif op==81 and a[0]==10: v[a[1]]=v[a[2]][a[3]]
                            elif op==129: v[a[1]]=v[a[2]]+v[a[3]]
                            elif op==131: v[a[1]]=v[a[2]]-v[a[3]]
                            elif op==133: v[a[1]]=v[a[2]]*v[a[3]]
                            elif op==184: v[a[1]]=v[a[2]]<v[a[3]]
                            elif op==12 and a[3]==43: v[a[1]]=max(v[a[5]],min(v[a[6]],v[a[4]]))
                            elif op==12 and a[3]==26: v[a[1]]=v[a[4]]**v[a[5]]
                            elif op==12 and a[3]==31: v[a[1]]=v[a[4]]**.5
                            elif op==169: v[a[1]]=v[a[3]] if v[a[2]] else v[a[4]]
                            elif op==80 and a[0]==13: v[a[1]]=tuple(v[t] for t in a[2:5])
                            elif op==99: stores.append(v[a[2]])
                        self.assertEqual(len(stores),2 if kind=='fused' else 1)
                        if kind=='fused':
                            for linear,encoded in zip(stores[0],reversed(stores[-1])):
                                self.assertAlmostEqual(srgb(linear**2),encoded,places=5)
                        if kind=='native':
                            return tuple(srgb(v*v) for v in reversed(stores[0]))
                        return stores[-1]
                    def srgb(x):
                        return 12.92*x if x<.0031308 else 1.055*x**(1/2.4)-.055
                    error=0
                    outputs=[]
                    for r,g,b in palette:
                        y=(r+2*g+b)/4
                        q=round(4095*(y/7)**.25)
                        def pack(c):
                            return min(1023,max(0,round(511*(1+c/max(14*(q/4095)**4,1e-12)))))/1023
                        actual=evaluate((q//4/1023,pack((r-b)/2),pack(g-y),q%4/3))
                        outputs.append(actual)
                        expected=tuple(map(srgb,(b,g,r)))
                        error+=sum(abs(x-y) for x,y in zip(actual,expected))
                    self.assertLess(error/(3*len(palette)),.002)
                    if kind=='decode': reference=outputs
                    elif kind=='native':
                        for actual,expected in zip(outputs,reference):
                            for x,y in zip(actual,expected): self.assertAlmostEqual(x,y,places=5)
                    else: self.assertEqual(outputs,reference)
