"""Android smoke test without a game dump. Check real SAF export before boot."""
import re, time, subprocess, xml.etree.ElementTree as ET, zipfile
from pathlib import Path

def adb(*args):
    return subprocess.check_output(['adb',*args],timeout=60)
def shell(*args):
    return adb('shell',*args).decode().strip()
def tap(label):
    for i in range(14):
        shell('uiautomator','dump','/sdcard/window.xml')
        xml=shell('cat','/sdcard/window.xml')
        root=ET.fromstring(xml)
        nodes=list(root.iter('node'))
        print(label,[(n.get('text') or n.get('content-desc')) for n in nodes if n.get('text') or n.get('content-desc')][:35],flush=True)
        # A slow emulator may stall the system home app at first boot.
        # Never suppress ANR dialogs from the app under test.
        if any(n.get('text')=="Pixel Launcher isn't responding" for n in nodes):
            close=next(n for n in nodes if n.get('text')=='Close app')
            x,y,u,v=map(int,re.findall(r'\d+',close.get('bounds')))
            shell('input','tap',str((x+u)//2),str((y+v)//2))
            time.sleep(2)
            continue
        if label.startswith(('FILES','EXPORT')):
            if any(n.get('package','').startswith('com.android.launcher') for n in nodes):
                shell('am','start','-W','-n','com.daedalus.gow2018.mali/com.gow3.android.MainActivity')
                time.sleep(3)
                continue
            prompt=next((n for n in nodes if re.fullmatch('cancel|cancelar|ok|allow|permitir|got it|close|continue',n.get('text',''),re.I)),None)
            if prompt is not None:
                x,y,u,v=map(int,re.findall(r'\d+',prompt.get('bounds')))
                shell('input','tap',str((x+u)//2),str((y+v)//2))
                time.sleep(1)
                continue
            capture('home')
        for n in nodes:
            if re.fullmatch(label,n.get('text') or n.get('content-desc',''),re.I):
                x,y,u,v=map(int,re.findall(r'\d+',n.get('bounds')))
                shell('input','tap',str((x+u)//2),str((y+v)//2))
                time.sleep(1)
                return
        if any(key in label for key in ("720p","540p","1080p","EXPORT","GRAPHICS","Quality","Performance","OFF")):
            area=next((n for n in nodes if n.get("scrollable")=="true" and
                       n.get("package")=="com.daedalus.gow2018.mali"),None)
            if area is not None:
                x,y,u,v=map(int,re.findall(r'\d+',area.get('bounds')))
                mid=str((x+u)//2)
                shell('input','swipe',mid,str(y+(v-y)*3//4),mid,str(y+(v-y)//3),'450')
        time.sleep(1)
    raise ValueError((label,[n.get('text') for n in root.iter('node') if n.get('text')][:40]))
def capture(name):
    Path('screen-'+name+'.png').write_bytes(adb('exec-out','screencap','-p'))
try:
    print(shell('getprop','ro.product.cpu.abilist'))
    print(adb('install','-r','-g',str(next(Path('out/release').glob('*.apk')))))
    print(shell('am','start','-W','-n','com.daedalus.gow2018.mali/com.gow3.android.MainActivity'))
    time.sleep(4)
    capture('initial')
    tap('FILES|ARQUIVOS')
    tap('EXPORT LOGS|EXPORTAR LOGS')
    capture('document')
    tap('SAVE|SALVAR')
    time.sleep(3)
    path=shell('find','/sdcard/Download','-name','GOW2018-Logs*.zip').splitlines()[0]
    for attempt in range(10):
        adb('pull',path,'check.zip')
        if zipfile.is_zipfile('check.zip'):
            break
        time.sleep(1)
    with zipfile.ZipFile('check.zip') as z:
        assert b'Log export requested' in z.read('logs/launcher.log')
    print('PASS: exported log archive with launcher events before game setup')
    tap('PATCHES')
    capture('patches')
    shell('uiautomator','dump','/sdcard/window.xml')
    assert 'VRS' not in shell('cat','/sdcard/window.xml')
    tap('ABOUT|SOBRE')
    time.sleep(1)
    capture('about')
    shell('uiautomator','dump','/sdcard/window.xml')
    about = shell('cat','/sdcard/window.xml')
    assert '0.1.0' in about and ('Donate' in about or 'Doar' in about), 'Version or donation action missing'
    tap('HOME|INÍCIO')
    tap('GRAPHICS|GRÁFICOS')
    tap(r'Ultra (?:Quality|qualidade)')
    tap(r'720p\s*▾')
    tap('1080p')
    tap(r'(?:Quality|Qualidade)')
    tap(r'(?:Performance|Desempenho)')
    tap('OFF|DESATIVADO')
    tap(r'1080p\s*▾')
    tap('720p')
    tap(r'(?:Performance|Desempenho)')
    tap('OFF|DESATIVADO')
    print('PASS: GSR2 presets by output and native reset')
    tap(r'720p\s*▾')
    tap('540p')
    capture('selected')
    shell('uiautomator','dump','/sdcard/window.xml')
    root=ET.fromstring(shell('cat','/sdcard/window.xml'))
    assert any(re.fullmatch(r'540p\s*▾',n.get('text','')) for n in root.iter('node')), '540p selection missing'
    print('PASS: 540p selected in output resolution')
finally:
    capture('last')
    print(shell('logcat','-d','AndroidRuntime:E','*:S')[-1800:])
