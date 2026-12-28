"""Overlaid R137 tree, overlaid candidate, output dir, reps, R136 logs."""
from pathlib import Path
import subprocess as sp,sys,re
here=Path(__file__).resolve().parent
root=here.parents[1]
v=Path('gpu/shadps4/video_core')
out=Path(sys.argv[3]).resolve();out.mkdir(exist_ok=True)
for name,path in zip(['baseline','candidate'],sys.argv[1:3]):
    s=(Path(path)/v/'renderer_vulkan/vk_draw_pipe.h').read_text()
    s=s[s.index('namespace Vulkan {'):]
    if name=='baseline':s=s.replace('namespace Vulkan','namespace Baseline')
    (out/(name+'.inc')).write_text(s)
rows=[]
for log,p in enumerate(sys.argv[5:]):
    s=Path(p).read_text(errors='replace')
    legacy='renderer=R123-' in s
    assert legacy or 'renderer=R136-' in s
    parts=s.split('Frame stats: ')
    for w,t in enumerate(parts[1:],1):
        d=int(re.search(r'(\d+) draws/frame',t)[1])
        if d<2500:continue
        fps=float(t.split()[0]);c,ms=re.search(r'(\d+) shader/pipeline compiles, ([.\d]+) ms',t).groups()
        if legacy and (int(c) or float(ms)):continue
        line=re.search('drains by reason/s: (.*)',t)[1]
        row=[log,w,d,c,ms]
        for label in ['ReleaseMem','WaitRegMem']:
            rate,pct=map(float,re.search(label+r'=(\d+) \(([.\d]+)%\)',line).groups())
            row.extend([round(rate/fps),1e7*pct/fps])
        counters=re.findall(r'GOW127 GpuComm batches=300 resumes=(\d+) first=(\d+)',parts[w-1])
        if legacy:
            # No GOW127 counter. Credit no scheduler time in this run.
            rows.append(' '.join(map(str,row+[-1])))
            continue
        assert len(counters)==1, (log,w,counters)
        total,first=map(int,counters[0])
        row.append(round((total-first)/300))
        rows.append(' '.join(map(str,row)))
assert rows
(out/'inputs').write_text('\n'.join(rows)+'\n')
sp.run(['g++','-std=c++20','-O3','-pthread','-I',out,'-I',Path(sys.argv[2]).resolve().parent,'-I',Path(sys.argv[2])/v/'amdgpu',here/'pipe.cpp','-o',out/'replay'],check=True)
with open(out/'times.csv','w') as dst:sp.run([out/'replay',sys.argv[4]],stdin=open(out/'inputs'),stdout=dst,check=True)
