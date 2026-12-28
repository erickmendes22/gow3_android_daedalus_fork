"""Linux host replay. Usage: python3 tests/r125/replay.py NEW_DIRECTORY [heavy_seeds]."""
from pathlib import Path
import sys, os, subprocess as sp, random, csv, statistics, shutil
here = Path(__file__).resolve().parent
root = here.parents[1]
prev = here.parent/'r124'
sys.path.insert(0, str(prev))
from core import code
out = Path(sys.argv[1]).resolve()
out.mkdir()
os.chdir(out)
vk = Path('gpu/shadps4/video_core/renderer_vulkan')
base = '623c12310d34c8edf560f857eb87a9d530cc9a0e'
def old(path):
    if os.getenv('R125_BASE'):
        return (Path(os.environ['R125_BASE'])/path).read_text()
    return sp.check_output(['git','-C',root,'show',base+':'+str(path)],text=True)

def part(s, start, end):
    a = s.index(start)
    return s[a:s.index(end,a)]

sched = (root/vk/'vk_scheduler.h').read_text()
Path('chunk.inc').write_text(part(sched,'class RecordChunk {','class Scheduler {'))
Path('record.inc').write_text(part(sched,'template <typename Func>\n    void Record(', '    /// Hands recorded'))
for i in (0,1):
    d = Path(str(i))
    shutil.copytree(root/'gpu',d/'gpu')
    if not i:
        (d/vk/'vk_rasterizer.cpp').write_text(old(vk/'vk_rasterizer.cpp'))
    for name in 'parallel r54 r55 r56 r57 r59 r60 r61 r68 r82 r83 r84 r86 r92 r93 r122'.split():
        path = Path(f'tools/android/bionic/gow2018-{name}.patch')
        patch = old(path) if not i and name=='r122' else (root/path).read_text()
        sp.run(['git','apply',*(['--recount'] if name=='parallel' else []),'-'],
               cwd=d,input=patch,text=True,check=True)
    s = (d/vk/'vk_pipeline_common.cpp').read_text()
    Path(f'd{i}.inc').write_text(part(s,'    if (uses_push_descriptors) {','    // Descriptor set updates'))
    s = (d/vk/'vk_rasterizer.cpp').read_text()
    Path(f'v{i}.inc').write_text(part(s,'    if (!sendStreams) {','\n}\n'))
    s = (d/vk/'vk_runtime.cpp').read_text()
    Path(f'c{i}.inc').write_text(part(s,'    const bool bounded = copies.size()', '    if (needs_flush) {'))
s=(Path('1')/vk/'vk_scheduler.cpp').read_text()
assert s.count('.storeOp = store125,')==2
Path('stores.inc').write_text(part(s,'    const bool read_only125','    const vk::RenderingAttachmentInfo depth_attachment'))
Path('after.inc').write_text(code(False))
flags=['g++','-O3','-std=c++20','-I.','-I',root/'gpu/shadps4','-I',root/'gpu/shim','-I',here]
sp.run([*flags,here/'pack.cpp','-o','default'],check=True)
sp.run(['taskset','-c','6','./default'],stdout=sp.DEVNULL,check=True)
extras=['-DGOW125_TEST_STREAMS','-DGOW125_TEST_SPARSE_COPY']
sp.run([*flags,*extras,here/'pack.cpp','-o','pack'],check=True)
with open('isolated.csv','w') as f:
    sp.run(['taskset','-c','6','./pack'],stdout=f,check=True)
def report(data, col, baseline):
    for m,rows in data.items():
        t=[float(row[col]) for row in rows]
        delta=[float(b[col])-x for b,x in zip(data[baseline],t)]
        print(m, 'median, p99, paired savings (us)', statistics.median(t),
              sorted(t)[int(.99*len(t))], round(statistics.median(delta),3), flush=True)
with open('isolated.csv') as f:
    samples=list(csv.reader(f))
report({m:[r for r in samples if int(r[0])==m] for m in range(8)},1,0)
seeds=int(sys.argv[2]) if len(sys.argv)>2 else 0
if not seeds: sys.exit()
# Extend the same R124 host fixture. Replay is outside the coordinator CPU timer.
src=(prev/'host/heavy.cpp').read_text()
src='#include "gow3_toggles.h"\n'+src
src=src.replace('int main(', '#include "pack.h"\nint main(')
src=src.replace(' unsigned checks=0;', ' PackTest::Batch batch; unsigned checks=0;')
src=src.replace(' auto before=us(t);',' batch.issue(mode>>3); auto before=us(t);')
src=src.replace(' assert(count_fault',' batch.verify(); assert(count_fault')
# Keep GC and fault policy fixed for all five R124-based treatments.
# Rotate their positions independently for each frame, across five runs.
src=src.replace('const int mode=atoi(argv[2]);', """
 const int slot=atoi(argv[2]);
 int mode=slot<0?0:7;
 mt19937 rotation(125+seed);
 array<int,5> treatments{7,15,23,39,63};""")
src=src.replace(' bytes=(frame/', """
 if(slot>=0){shuffle(treatments.begin(),treatments.end(),rotation);mode=treatments[slot];}
 bytes=(frame/""")
assert 'mode=treatments[slot]' in src
Path('combined.cpp').write_text(src)
driver=(prev/'heavy.py').read_text()
driver=part(driver,'gpu=root/', 'rng=random.Random')
driver=driver.replace("here/'heavy.cpp'", "*extras,'-I',here,'-I',suite,'combined.cpp'")
exec(driver,dict(globals(),suite=here,__file__=str(prev/'heavy.py')))
order=[-1,0,1,2,3,4]
rng=random.Random(125)
data={m:[] for m in [0,7,15,23,39,63]}
for seed in range(seeds):
    rng.shuffle(order)
    for slot in order:
        output=sp.check_output(['taskset','-c','2,3','./case',str(seed),str(slot)],text=True)
        for row in csv.reader(output.splitlines()):
            data[int(row[14])].append(row)
for mode,rows in data.items():
    rows.sort(key=lambda r:(int(r[0]),int(r[1])))
    with open(str(mode)+'.csv','w') as f:
        csv.writer(f).writerows(rows)
    assert len(rows)==len({tuple(r[:2]) for r in rows})==335*seeds
    assert all(a[:5]+a[11:12]==b[:5]+b[11:12] for a,b in zip(data[0],rows))
for col in [13,10,7]:
    print('column',col)
    report(data,col,7)
