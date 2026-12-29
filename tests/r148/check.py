"""Linux host checks. Pass an optional private gpu-capture directory for grid replay."""
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch
import os, subprocess as sp, sys, re, struct, random, xml.etree.ElementTree as ET
root=Path(__file__).resolve().parents[2]
os.chdir(root)
sys.path.insert(0,str(root))
from scripts import gow2018 as game
src=Path('android-launcher/app/src/main')
for lang in (src/'res').glob('values*/strings.xml'):
    labels=[e.text for e in ET.parse(lang).getroot() if e.get('name','').startswith('gow_gsr')]
    if labels: assert len(labels)==4 and not any(re.search(r'[0-9]×|[0-9]p',t) for t in labels)
for rel in ('feature/mods/ModsScreen.kt','feature/settings/SettingsScreen.kt'):
    s=(src/'java/com/gow3/android'/rel).read_text()
    assert '✓ ' not in s and 'NordicOptions(' in s
shell=Path('tools/android/bionic/run-bionic.sh').read_text()
sp.run(['bash','-n','tools/android/bionic/run-bionic.sh'],check=True)
setup=shell[shell.index('# Migrate obsolete UI'):shell.index('unset GOW2018_UBWC54')]
setup+=shell[shell.index('    render57=$resolution'):shell.index('    echo "GOW57 schedule=')]
setup+='\nprintf "%s %s %s" "$resolution" "$GOW95_SKY_720" "${GOW148_SKY_NATIVE:-${GOW129_VIEWPORT:-1280x720}}"'
cases={'native':'native','720p':'720p','540p':'540p','360p':'360p','gsr720q':'540p','gsr720p':'360p',
       'gsr1080q':'720p','gsr1080p':'540p','1920x1080':'native','1280x720':'720p','960x540':'540p','640x360':'360p'}
for selection,internal in cases.items():
    w,h=game.MODES.get(internal,(1920,1080))
    line=sp.check_output(['bash','-c',setup],env={'GOW3_ANDROID_PORT':'1','resolution':selection},text=True)
    assert line.splitlines()[-1]==f'{internal} 1 {w}x{h}',(selection,line)
with patch.dict(os.environ,{'GOW109_SURFACES':'1'}):
    for mode,(w,h) in dict(game.MODES,native=(1920,1080)).items():
        for choice in ['auto','540p','360p','288p','240p','180p']:
            writes=list(game.plan('60',mode,'0',reflections=choice))
            got=[struct.unpack('<II',new) for at,old,new in writes if at in (0x10097e0,0x1009800,0x1009820,0x1009840)]
            target=game.SURFACES.get(choice,(w,h))
            if target[1]>=h: target=w,h
            assert got==([] if target==(1920,1080) else [target]*4),(mode,choice,got)
print('12 modes/aliases, 36 surface selections OK')
with TemporaryDirectory() as tmp:
    d=Path(tmp)
    sp.run(['cc','-O2','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','tests/r147/prt.c','-o',d/'prt'],check=True)
    rng=random.Random(148)
    offsets=[0,0x4600000000-262144]+[rng.randrange(0x4600000000//262144)*262144 for _ in range(4096)]
    sp.run([d/'prt'],input=''.join(f'{i:x} 262144\n' for i in offsets),text=True,check=True)
    sp.run(['cc','-O2','-ffunction-sections','-fdata-sections','-Wl,--gc-sections','tests/r148/reserve.c','-o',d/'reserve'],check=True)
    for addr in ('3380000000','33a0000000','3e00000000','4600000000','5000000000','7820000000'):
        sp.run([d/'reserve',addr],check=True)
    sp.run(['c++','-std=c++20','-fsanitize=undefined','-O2','tests/r147/sparse.cpp','-o',d/'sparse'],check=True)
    sp.run([d/'sparse'],check=True)
    sp.run(['c++','-std=c++20','-fsyntax-only','-x','c++','-'],input='#include "gpu/shadps4/video_core/renderer_vulkan/gow57_schedule.h"\n',text=True,check=True)
if len(sys.argv)>1:
    import numpy as np
    capture=Path(sys.argv[1])
    # Replay only frames with a real tag and a depth plane. Use the
    # downsampled inputs as a grid, never as evidence of a full GPU render.
    import sky as replay
    frames={}
    for p,k,addr,w,h,f in re.findall(r'grid (\d+.raw) (\S+) addr=(\w+) (\d+)x(\d+) .*?flip=(\d+) ',(capture/'passes.txt').read_text()):
        kind={'101b440000':'z','1024950000':'hdr','10259d0000':'material'}.get(addr)
        if kind and k in ('lighting-scalar','hdr-full1','draw-input','compute-out'):
            frames.setdefault((f,int(w),int(h)),{})[kind]=capture/p
    totals=np.zeros(6,dtype=int)
    for (frame,w,h),row in frames.items():
        if not {'z','hdr','material'}<=row.keys():continue
        sky=np.fromfile(row['material'],'<u4').reshape(54,96)==0x99ff
        assert np.array_equal(sky,np.fromfile(row['z'],'<f4').reshape(54,96)>9000)
        hdr=np.fromfile(row['hdr'],'<f2').reshape(54,96,4).astype(float)
        stride=(13*h+360)//720
        samples={(i*stride,j*stride):tuple(hdr[j,i]) for j,i in np.ndindex(sky.shape)}
        changed=np.zeros_like(sky)
        for j,i in np.ndindex(sky.shape):
            x,y=i*stride,j*stride
            value=samples[x,y]
            out,n=replay.run(replay.programs[w,h],w,h,x,y,samples,sky[j,i],value)
            if not sky[j,i]:assert n==0 and out==value
            changed[j,i]=out!=value
        z=hdr[:,:,3]
        conflict=sky&(z>0)&(z<9000)
        before=conflict&(z<100)&(hdr[:,:,1]<.01)
        totals += [1,before.sum(),conflict.sum(),(conflict&changed).sum(),
                   (changed&~conflict).sum(),(changed&~sky).sum()]
    assert totals[0] and not totals[-1]
    print('Grid replay: frames, old candidates, conflicts, repaired, other sky changes, non-sky changes',totals)
