"""Synthetic locality sensitivity, grouped Work55 counts, never real address order."""
from collections import defaultdict
from pathlib import Path
from revisions import refs,root,here
import subprocess as sp,tempfile,random,sys
with tempfile.TemporaryDirectory() as d:
    path=Path(d)
    for v,ref in refs.items():
        f=path/'runtime_memory.c'
        f.write_bytes(sp.check_output(['git','show',ref+':src/runtime_memory.c'],cwd=root)
                      if ref else (root/'src/runtime_memory.c').read_bytes())
        sp.run(['gcc','-std=gnu11','-O3','-ffunction-sections','-fdata-sections',
                '-I',path,'-I',root/'src',here/'weighted.c','-pthread','-Wl,--gc-sections',
                '-o',path/str(v)],check=True)
    rng=random.Random(122)
    versions=list(refs)
    for trace in map(Path,sys.argv[1:]):
        frames=defaultdict(list)
        for line in trace.read_text().splitlines():
            frame,stage,key,binding=line.split()
            frames[int(frame)].append((stage,key,binding))
        for run in range(6):
            rng.shuffle(versions)
            cases=[]
            for frame,items in sorted(frames.items()):
                lut={k:rng.randrange(4096) for k in sorted(set(items))}
                cases.append(f'{frame} {len(items)} '+' '.join(str(lut[k]) for k in items))
            batch='\n'.join(cases)+'\n'
            for v in versions:
                rows=sp.check_output(['taskset','-c','6',path/str(v)],input=batch,text=True)
                for line in rows.splitlines(): print(trace.stem,run,v,line,sep=',')
