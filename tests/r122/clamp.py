"""Compile each revision as a separate executable, including its own VM table."""
from pathlib import Path
from revisions import refs,root,here
import subprocess as sp,tempfile,random
with tempfile.TemporaryDirectory() as d:
    path=Path(d)
    for version,sha in refs.items():
        f=path/'runtime_memory.c'
        f.write_bytes(sp.check_output(['git','show',sha+':src/runtime_memory.c'],cwd=root)
                      if sha else (root/'src/runtime_memory.c').read_bytes())
        exe=path/str(version)
        sp.run(['gcc','-std=gnu11','-O3','-ffunction-sections','-fdata-sections',
                '-I',path,'-I',root/'src',here/'clamp.c','-pthread','-Wl,--gc-sections',
                '-o',exe],check=True)
        sp.run([exe],check=True)
    rng=random.Random(122)
    versions=list(refs)
    for run in range(12):
        rng.shuffle(versions)
        for v in versions:
            rows=sp.check_output(['taskset','-c','6',path/str(v),'time'],text=True)
            for line in rows.splitlines():
                print(run,v,line,sep=',')
