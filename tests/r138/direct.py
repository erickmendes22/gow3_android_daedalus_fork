"""After layers.py + check.py. Optional second path points at an R138 reference run."""
import sys, subprocess as sp, re
from pathlib import Path
out=Path(sys.argv[1]).resolve()
ref=Path(sys.argv[2]).resolve() if len(sys.argv)>2 else out
amd=Path('candidate/gpu/shadps4/video_core/amdgpu')
for run,name in ((ref,'reference'),(out,'direct')):
    src=(run/amd/'liverpool.cpp').read_text()
    pieces=re.findall(r'bool retry138 = false;\s+while \(!wait_reg_mem->Test\(regs.reg_array\)\) \{.*?YIELD_(?:ASC|GFX)\(\w*\);.*?\n +\}',src,re.S)
    assert len(pieces)==2
    assert ''.join(pieces[0].replace('YIELD_GFX()', 'YIELD_ASC(vqid)').split())==''.join(pieces[1].split())
    (out/(name+'.inc')).write_text(pieces[1])
(out/'refloop.inc').write_text((ref/'newloop.inc').read_text())
src=Path(__file__).with_name('direct.cpp')
sp.run(['g++','-O3','-std=c++20','-pthread','-I',out,'-I',out/amd,src,'-o',out/'direct'],check=True)
sp.run([out/'direct',*sys.argv[3:]],check=True,timeout=90)
