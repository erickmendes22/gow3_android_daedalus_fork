"""Guard the real classic controller contract and localized release UI."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT=Path(__file__).resolve().parents[1]
MAIN=ROOT/'android-launcher/app/src/main'
JAVA=MAIN/'java'
FEX=JAVA/'ro/cobrabm/fexdroid'

class ReleaseUI(unittest.TestCase):
    def test_style_switch_routes_and_releases_pressed_state(self):
        overlay=(FEX/'TouchControllerOverlay.java').read_text()
        game=(FEX/'GameActivity.java').read_text()
        settings=(JAVA/'com/gow3/android/feature/settings/GeneralSettingsScreen.kt').read_text()
        self.assertIn('this::chooseControllerStyle',game)
        self.assertIn('controllerOverlay.setStyle(style)',game)
        self.assertIn('ControllerStyle.set(context,value)',settings)
        self.assertIn('controllerStyle = ControllerStyle.read(context)',settings)
        self.assertIn('release(); weaponsOpen=false; editing=false;',overlay)
        self.assertIn('classic=next; loadLayout(); geometryChanged(); invalidate();',overlay)
        self.assertIn('drawStick(c,"leftstick"); drawStick(c,"rightstick")',overlay)
        self.assertIn('circle(c,"l3"',overlay)
        self.assertIn('circle(c,"r3"',overlay)
        self.assertIn('if (!classic && "rightstick".equals(name)) dodgeOrigin=',overlay)
        self.assertIn('ControllerGeometry.directionVisible(classic,editing,save,weaponsOpen)',overlay)
        self.assertIn('boolean hidden(String name) { return ControllerGeometry.hidden(classic,name); }',overlay)
    def test_complete_active_language_resources(self):
        def strings(folder):
            nodes=ET.parse(MAIN/'res'/folder/'strings.xml').getroot().findall('string')
            names=[node.get('name') for node in nodes]
            self.assertEqual(len(names),len(set(names)),folder)
            return {node.get('name'):node.text or '' for node in nodes}
        en,pt=strings('values'),strings('values-pt-rBR')
        self.assertEqual(set(en),set(pt))
        for key in en:
            fmt=lambda s:sorted(re.findall(r'%\d+\$[dsf]',s))
            self.assertEqual(fmt(en[key]),fmt(pt[key]),key)
        self.assertEqual(pt['controller_style_classic'],'Clássico')
        self.assertEqual(pt['controller_style_actions'],'Ações')
        self.assertEqual(pt['popup_cheats_title'],'Trapaças')
        self.assertEqual(pt['home_vsync_on'],'VSync ativado')
        self.assertIn('ARM64',pt['settings_direct_game_desc'])
        language=(JAVA/'com/gow3/android/data/LanguageManager.kt').read_text()
        self.assertIn('getString(KEY_LANGUAGE, FOLLOW_SYSTEM)',language)
        self.assertIn('else Locale.ENGLISH',language)
    def test_release_appearance_and_real_notices(self):
        theme=(JAVA/'com/gow3/android/ui/theme/Theme.kt').read_text()
        nav=(JAVA/'com/gow3/android/ui/LauncherScreen.kt').read_text()
        about=(JAVA/'com/gow3/android/feature/about/AboutScreen.kt').read_text()
        self.assertIn('DaedalusColors',theme)
        self.assertNotIn('dynamicLightColorScheme',theme)
        self.assertNotIn('Purple80',theme)
        self.assertIn('R.drawable.ic_home',nav)
        self.assertIn('R.drawable.ic_info',nav)
        self.assertIn('release-notices/index.txt',about)
        self.assertNotIn('.clickable { }',about)
    @unittest.skipUnless(shutil.which('javac') and shutil.which('java'),'JDK required')
    def test_real_geometry_and_preferences(self):
        sources={
            'android/content/Context.java':'''package android.content;
public class Context {
 public static final int MODE_PRIVATE=0;
 final SharedPreferences prefs=new SharedPreferences();
 public SharedPreferences getSharedPreferences(String name,int mode){return prefs;}
}''',
            'android/content/SharedPreferences.java':'''package android.content;
import java.util.HashMap;
public class SharedPreferences {
 private final HashMap<String,String> values=new HashMap<>();
 public String getString(String key,String fallback){return values.getOrDefault(key,fallback);}
 public Editor edit(){return new Editor();}
 public class Editor {
  String key,value;
  public Editor putString(String k,String v){key=k;value=v;return this;}
  public boolean commit(){values.put(key,value);return true;}
 }
}''',
            'ro/cobrabm/fexdroid/ControllerGeometry.java':(FEX/'ControllerGeometry.java').read_text(),
            'ro/cobrabm/fexdroid/ControllerStyle.java':(FEX/'ControllerStyle.java').read_text(),
            'ro/cobrabm/fexdroid/Harness.java':'''package ro.cobrabm.fexdroid;
import android.content.Context;
import java.util.HashSet;
public class Harness {
 public static void main(String[] args) {
  Context c=new Context();
  assert ControllerStyle.read(c).equals(ControllerStyle.ACTIONS);
  assert ControllerStyle.set(c,ControllerStyle.CLASSIC);
  assert ControllerStyle.read(c).equals(ControllerStyle.CLASSIC);
  assert !ControllerStyle.set(c,"unknown");
  assert ControllerStyle.read(c).equals(ControllerStyle.CLASSIC);
  assert ControllerStyle.set(c,ControllerStyle.ACTIONS);
  assert ControllerStyle.read(c).equals(ControllerStyle.ACTIONS);
  var names=ControllerGeometry.NAMES;
  assert names.length==ControllerGeometry.ACTION.length;
  assert names.length==ControllerGeometry.CLASSIC.length;
  var keys=new HashSet<String>();
  for(String name:names)for(String axis:new String[]{"x","y","size"}) {
   assert keys.add(ControllerGeometry.key(true,axis,name));
   assert keys.add(ControllerGeometry.key(false,axis,name));
  }
  assert ControllerGeometry.key(false,"x","cross").equals("gow3_mobile_v218_x_cross");
  assert ControllerGeometry.hidden(false,"l3");
  assert ControllerGeometry.hidden(false,"r3");
  assert !ControllerGeometry.hidden(true,"l3");
  assert !ControllerGeometry.hidden(true,"r3");
  assert ControllerGeometry.hidden(true,"rage");
  assert ControllerGeometry.hidden(true,"weapons");
  assert !ControllerGeometry.hidden(false,"rage");
  assert !ControllerGeometry.hidden(false,"weapons");
  assert ControllerGeometry.directionVisible(true,false,false,false);
  assert !ControllerGeometry.directionVisible(false,false,false,false);
  assert ControllerGeometry.directionVisible(false,false,true,false);
  assert ControllerGeometry.directionVisible(false,false,false,true);
  for(int i=0;i<names.length;i++){
   if(ControllerGeometry.hidden(true,names[i]))continue;
   float[] a=ControllerGeometry.CLASSIC[i];
   assert a[0]>=25&&a[0]<=1255&&a[1]>=25&&a[1]<=551;
   for(int j=i+1;j<names.length;j++){
    if(ControllerGeometry.hidden(true,names[j]))continue;
    float[] b=ControllerGeometry.CLASSIC[j];
    // No overlapping visible circular control centers at default scale.
    assert Math.hypot(a[0]-b[0],a[1]-b[1])>=54:names[i]+"/"+names[j];
   }
  }
 }
}'''
        }
        with tempfile.TemporaryDirectory() as tmp:
            work=Path(tmp)
            files=[]
            for name,content in sources.items():
                target=work/name
                target.parent.mkdir(parents=True,exist_ok=True)
                target.write_text(content,encoding='utf-8')
                files.append(str(target))
            subprocess.run(['javac','-encoding','UTF-8','-d',str(work/'classes'),*files],check=True)
            subprocess.run(['java','-ea','-cp',str(work/'classes'),'ro.cobrabm.fexdroid.Harness'],check=True)

if __name__=='__main__': unittest.main()
