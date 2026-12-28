"""R139 logs only. Usage: replay.py layers_dir private_log [repetitions].
Run r138/check.py first. Writes private CSVs to layers_dir.
"""
from pathlib import Path
import re, subprocess as sp, sys, statistics as st, csv
out=Path(sys.argv[1]).resolve()
v=out/'candidate/gpu/shadps4/video_core'
here=Path(__file__).resolve().parent
text=Path(sys.argv[2]).read_text(errors='replace')
assert 'renderer=R139-' in text
rows=[]
for i,block in enumerate(text.split('Frame stats: ')[1:],1):
    header=block.splitlines()[0]
    dr=int(re.search(r'(\d+) draws/frame',header)[1])
    count,ms=re.search(r'(\d+) shader/pipeline compiles, ([.\d]+) ms',header).groups()
    if dr<2500 or int(count) or float(ms):continue
    fps=float(header.split()[0])
    drains=re.findall(r'Draw pipe: [^\n]*stage A waited.*?\n(?:GOW83[^\n]*\n)?  drains by reason/s: ([^\n]+)',block)
    counters=re.findall(r'GOW127 GpuComm batches=300 resumes=(\d+) first=(\d+) reused=(\d+)[^\n]*\nGOW138 poll retries=(\d+) parks=(\d+)\nGOW139 avoided coroutine resumes=(\d+)',block)
    # Never borrow a sample from the previous window or infer synchronous frames.
    if not drains or not counters:
        print('unmatched window',i,file=sys.stderr)
        continue
    total,first,reused,retries,parks,avoided=map(int,counters[-1])
    assert total-first==reused and parks<=retries and avoided<=retries+total
    row=[i,dr]
    for label in ('ReleaseMem','WaitRegMem'):
        rate,pct=map(float,re.search(label+r'=(\d+) \(([.\d]+)%\)',drains[-1]).groups())
        row.extend([round(rate/fps),round(1e7*pct/fps)])
    rows.append(row+[parks,retries,avoided,reused,len(counters),len(drains)])
assert rows
(out/'samples140.csv').write_text('window,draws,release,release_ns,wait,wait_ns,parks,retries,avoided,reused,polls,pipes\n'+
    ''.join(','.join(map(str,row))+'\n' for row in rows))
# Reuse the actual DrawPipe code and the host stubs from the previous harness.
pipe=(v/'renderer_vulkan/vk_draw_pipe.h').read_text()
(out/'candidate.inc').write_text(pipe[pipe.index('namespace Vulkan {'):])
ref=out/'r139/gpu/shadps4/video_core'
before=(ref/'renderer_vulkan/vk_draw_pipe.h').read_text()
before=before[before.index('namespace Vulkan {'):].replace('namespace Vulkan','namespace Control')
poll=(ref/'amdgpu/gow138_wait.h').read_text().replace('namespace AmdGpu','namespace PollControl')
loop=(ref/'amdgpu/liverpool.cpp').read_text()
loop=loop[loop.index('        curr_qid = -1;'):loop.index('        if (submit_done)')]
old=(out/'scheduler.h').read_text().replace('struct Schedule','struct Reference').replace('AmdGpu::Poll138','PollControl::Poll138')
old=old.replace('#include "newloop.inc"',loop)
(out/'reference140.inc').write_text(before+'\n'+poll+'\n'+old)
stub=(here.parent/'r138/pipe.cpp').read_text().split('struct Fence')[0].replace('#include "baseline.inc"','#include "reference140.inc"')
(out/'host140.h').write_text(stub)
sp.run(['g++','-std=c++20','-O3','-pthread','-I',out,'-I',v/'amdgpu','-I',v,
        here/'bench.cpp','-o',out/'bench140'],check=True)
with (out/'times140.csv').open('w') as dst:
    sp.run([out/'bench140',sys.argv[3] if len(sys.argv)>3 else '9'],
           input=''.join(' '.join(map(str,row[:7]))+'\n' for row in rows),
           text=True,stdout=dst,check=True,timeout=70)
data=list(csv.DictReader((out/'times140.csv').open()))
def pairs(mode,key):
    ref={(r['w'],r['skew'],r['rep']):float(r[key]) for r in data if r['mode']=='0'}
    return [ref[r['w'],r['skew'],r['rep']]-float(r[key]) for r in data if r['mode']==str(mode)]
for mode in (0,1,2,4,3,7,8):
    print('mode',mode,'median saved ms (producer,wall,worker)',*[round(st.median(pairs(mode,k)),4) for k in ['cpu','wall','worker']],
          'wall p99',round(st.quantiles([float(r['wall']) for r in data if r['mode']==str(mode)],n=100,method='inclusive')[98],4))
assert st.median(pairs(8,'wall'))<-.6
