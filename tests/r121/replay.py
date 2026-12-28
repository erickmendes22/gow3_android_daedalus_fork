"""Linux x86-64, gcc C++20. Run with a full checkout, cores 2..6 available.
python3 tests/r121/replay.py OUT_DIR [SEEDS]
CSV: seed,frame,bytes,evictions,hits,prepare_us,draw_us,writer_us,copy_wait_us,
wait_us,total_us,populated_pct,locks,coordinator_cpu_us,mask_calls,mask_checksum,mode.
Only the GC and specialization policies vary historically. CPU fixtures use
mprotect, a simulated image registry, memcpy, mock Vulkan states and no driver.
The recorder and copy pool gate submission. The writer is joined separately.
"""
import csv
import os
import random
import subprocess as sp
import sys
from pathlib import Path

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parent))
from test_gow2018_r121 import Regression121

repo = here.parents[1]
gpu = repo / 'gpu/shadps4'
shim = repo / 'gpu/shim'
out = Path(sys.argv[1]).resolve()
out.mkdir(parents=True, exist_ok=False)
seeds = int(sys.argv[2]) if len(sys.argv)>2 else 5
os.chdir(out)
os.environ['GPUROOT'] = str(gpu)
os.environ.pop('GOW121_LEGACY_UPLOAD', None)
os.environ.pop('GOW116_TICK_GC', None)
os.environ.pop('GOW120_LEGACY_GC', None)
refs = {'110':'640466cdca710fa8d32d201596c5ce7b56d794b4',
        '114':'990492cc1dcd3ac0b7e254b10c2998465988d9d4',
        '117':'178a1f4e15c655cef6825b88d743bb49d393f7aa'}
for v,sha in refs.items():
    d = Path('v'+v)
    d.mkdir()
    paths = ['video_core/texture_cache/texture_cache.cpp','shader_recompiler/specialization.h',
             'video_core/renderer_vulkan/vk_pipeline_cache.cpp']
    if v=='117':
        paths.append('video_core/renderer_vulkan/gow116_memory.h')
    for p in paths:
        if os.getenv('R121_SNAPSHOTS'):
            data = (Path(os.environ['R121_SNAPSHOTS'])/d/Path(p).name).read_bytes()
        else:
            data = sp.check_output(['git','-C',repo,'show',sha+':gpu/shadps4/'+p])
        (d/Path(p).name).write_bytes(data)
versions = [*refs, '120']
for tool in ['gen.py','spec.py','pages.py']:
    sp.run([sys.executable,here/tool,*versions],check=True)
Path('common').mkdir()
Path('common/thread.h').write_bytes((here/'pin.in').read_bytes())
Path('mrt.inc').write_text(Regression121().mrt_source())
buf = (gpu/'video_core/buffer_cache/buffer_cache.cpp').read_text()
a = buf.index('        // Large streaming requests')
b = buf.index('        return staging.buffer;',buf.index('struct HostCopy',a))
body = buf[a:b].replace('if (split121','if (split && split121').replace('boost::container::small_vector','GroupVec')
Path('f.h').write_text((here/'upload.in').read_text()+body+'return staging.buffer;\n}};\n')
for v in versions:
    sp.run(['g++','-std=c++20','-pthread','-O3','-I.','-Iv'+v,'-I',gpu,'-I',shim,
            '-DHEADER="spec'+v+'.inc"','-DFAST='+str(int(v=='120')),
            here/'burst.cpp',shim/'gow3_copy.cpp','-o','l'+v],check=True)
rng = random.Random(121)
variants = {v:0 for v in versions}
variants.update(fault=1,upload=2,mrt=4,both=3,full=7)
for i in range(seeds):
    order = list(variants)
    rng.shuffle(order)
    for v in order:
        with open(v+'.csv','a') as f:
            sp.run(['taskset','-c','2,3','./l'+(v if v in versions else '120'),
                    str(i),str(variants[v])],stdout=f,check=True)
rows = {v:list(csv.reader(open(v+'.csv'))) for v in variants}
for v,r in rows.items():
    assert len(r)==335*seeds
    assert [(x[:3],x[15]) for x in r]==[(x[:3],x[15]) for x in rows['110']]
    if v not in refs:
        assert [x[3:5] for x in r]==[x[3:5] for x in rows['120']]
    print(v,'max evictions',max(int(x[3]) for x in r),'scans',sum(int(x[14]) for x in r))
# Match all samples by seed and frame. The controlled LRU fixture must expose
# historical burstiness before any host timing is interpreted.
def peak(policy):
    return max(int(r[3]) for r in rows[policy])


assert peak('117') > max(peak('110'), peak('114'))
assert peak('full') == peak('120') < peak('117')
assert all(int(x[12]) == (0 if x[11]=='0' else 45 if x[11]=='50' else 89)
           for x in rows['full'])
assert all(int(x[14]) == 2*int(y[14]) for x,y in zip(rows['120'], rows['full']))
if os.getenv('R121_CROSSOVER'):
    with open('cross.csv','w') as out_file:
        for i in range(int(os.environ['R121_CROSSOVER'])):
            sp.run(['taskset','-c','2,3','./l120',str(i),'-1'], stdout=out_file,check=True)
