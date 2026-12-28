"""Run on a Linux host. Arguments: fresh output dir, repetitions, R123 log paths."""
import os,re,subprocess as sp,sys
from pathlib import Path
here=Path(__file__).resolve().parent
root=here.parents[1]
out=Path(sys.argv[1]).resolve()
reps=int(sys.argv[2])
logs=[Path(p).resolve() for p in sys.argv[3:]]
assert reps>0 and logs
def get(s,p):
    m=re.search(p,s)
    if not m: raise ValueError(p)
    return float(m[1])


def profiles(path):
    log=path.read_text(errors='replace')
    assert 'renderer=R123-' in log
    parts=log.split('Frame stats: ')
    for i,t in enumerate(parts[1:],1):
        draws=int(get(t,r'(\d+) draws/frame'))
        if draws<1800:continue
        fps=float(t.split()[0])
        n=int(get(parts[i-1],r'copy wait frames=(\d+)'))
        compile_count=int(get(t,r'(\d+) shader/pipeline compiles'))
        if compile_count and draws<2500:continue
        rates=re.search(r'drains by reason/s: (.*)',t)[1]
        row=[i,compile_count,draws,get(t,r'GpuComm cpu=([.\d]+)')/n]
        row.append(round(get(t,r"Draw pipe: (\d+) draws/s pipelined")/fps))
        for label in ['WaitRegMem','IndirectBuffer','ReleaseMem','DmaData','rasterizer']:
            rate,share=map(float,re.search(label+r'=(\d+) \(([.\d]+)%\)',rates).groups())
            row.extend([max(1,round(rate/fps)),round(1e7*share/fps)])
        yield row

# Reuse the actual overlay order and Vulkan mock payloads, stopping before timing.
runner=here.parent/'r125/replay.py'
source=runner.read_text().split("sp.run([*flags,here/'pack.cpp'")[0]
exec(source,dict(__file__=str(runner)))
vk=Path('gpu/shadps4/video_core/renderer_vulkan')
pipe=(out/'1'/vk/'vk_draw_pipe.h').read_text()
assert 'indirect || reason == ReasonRasterizer' in pipe
(out/'pipe.inc').write_text(pipe[pipe.index('namespace Vulkan {'):])
# The R125 runner uses today's r61 overlay in both trees. Get the historical descriptor
# definition separately, or read its verified export on a shallow checkout.
patch=Path('tools/android/bionic/gow2018-r61.patch')
old=(Path(os.environ['R126_BASE'])/patch).read_text() if 'R126_BASE' in os.environ else sp.check_output(['git','-C',root,'show','c66b8fbd9c32031490ba1ec594c17270a0631a16:'+str(patch)],text=True)
desc=old.split('+++ b/'+str(vk/'gow61_desc.h')+'\n')[1].splitlines()[1:]
(out/'old.inc').write_text(('\n'.join(l[1:] for l in desc)+'\n').replace('namespace Vulkan','namespace Old'))
rows=[[num,*row] for num,p in enumerate(logs) for row in profiles(p)]
assert rows
(out/'inputs').write_text(''.join(' '.join(map(str,r))+'\n' for r in rows))
sp.run(['g++','-std=c++20','-O3','-pthread','-I.', '-I',here.parent/'r125','-I',root/'gpu/shadps4','-I',root/'gpu/shim',here/'pipe.cpp','-o','pipe'],check=True)
with open('times.csv','w') as f:
    sp.run(['./pipe',str(reps)],stdin=open('inputs'),stdout=f,check=True)
sp.run(['g++','-std=c++20','-O3','-pthread','-I.', '-I',here.parent/'r125','-I',root/'gpu/shadps4','-I',root/'gpu/shim',here/'ring.cpp','-o','ring'],check=True)
with open('ring.csv','w') as f:
    sp.run(['./ring'],stdout=f,check=True)
