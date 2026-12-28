from pathlib import Path
import os, subprocess, tempfile, unittest
from unittest.mock import patch
from test_gow2018_r129 import launch

ROOT=Path(__file__).resolve().parents[1]
B=ROOT/'tools/android/bionic'
class R146(unittest.TestCase):
    def test_android_profiles(self):
        with patch.dict(os.environ,GOW3_ANDROID_PORT='1'):
            for mode,src,dst in [('720q','960x540','1280x720'),('720p','640x360','1280x720'),
                                 ('1080q','1280x720','1920x1080'),('1080p','960x540','1920x1080')]:
                self.assertEqual(launch('gsr'+mode)[2:5],[src,dst,'1'])
                self.assertEqual(launch('gsr'+mode),launch('fsr'+mode))
            for old in ('fsr720b','fsr720e','gsr720b','gsr720e','424p','480p'):
                self.assertEqual(launch(old),launch('720p'))
            for mode in ('native','720p','540p','360p'):
                self.assertEqual(launch(mode)[2:5],['off','off','0'])
    def test_live_display(self):
        src=r"""
#include "geometry.h"
#include <assert.h>
int main(){
 int w,h;
 for(int i=0;i<100;i++){
   gow3_display_size(2688,1216,1280,720,i%2,&w,&h);
   assert(w==(i%2?2688:2161)&&h==1216);
   gow3_display_size(1440,1440,1920,1080,i%2,&w,&h);
   assert(w==1440&&h==(i%2?1440:810));
 }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'display'
            subprocess.run(['gcc','-std=c11','-x','c','-','-I',B/'present','-o',exe],input=src,text=True,check=True)
            subprocess.run([exe],check=True)
        activity=(ROOT/'android-launcher/app/src/main/java/ro/cobrabm/fexdroid/GameActivity.java').read_text()
        toggle=activity.split('void toggleAspect() {')[1].split('\n    }')[0]
        self.assertIn('Gow3Present.setFullscreen(full)',toggle)
        self.assertNotIn('restartGame',toggle)

    def test_icon_resources(self):
        import xml.etree.ElementTree as ET
        res=ROOT/'android-launcher/app/src/main/res'
        attr='{http://schemas.android.com/apk/res/android}drawable'
        for name in ('ic_launcher','ic_launcher_round'):
            icon=ET.parse(res/f'mipmap-anydpi/{name}.xml')
            self.assertEqual(icon.find('foreground').get(attr),'@drawable/ic_launcher_foreground')
            self.assertEqual(icon.find('monochrome').get(attr),'@drawable/gow18_mono')
        layers=ET.parse(res/'drawable/ic_launcher_foreground.xml')
        self.assertEqual(layers.find('item/inset').get(attr),'@drawable/gow18_badge')
        self.assertEqual(layers.findall('item')[-1].get(attr),'@drawable/gow18_lettering')
        for name in ('gow18_mono','gow18_lettering'):
            self.assertTrue(ET.parse(res/f'drawable/{name}.xml').findall('.//path'))
        self.assertEqual((res/'drawable-nodpi/gow18_badge.webp').read_bytes()[8:12],b'WEBP')
