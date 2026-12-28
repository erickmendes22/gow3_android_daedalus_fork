"""Linux host. Run with a new output directory and a positive seed count."""
from core import root,code,Path,os,sp,sys
import random,csv
out=Path(sys.argv[1]).resolve()
out.mkdir()
os.chdir(out)
gpu=root/'gpu/shadps4'
shim=root/'gpu/shim'
here=Path(__file__).resolve().parent/'host'
os.environ['GPUROOT']=str(gpu)
for key in ('GOW121_LEGACY_UPLOAD','GOW116_TICK_GC','GOW120_LEGACY_GC'):
    os.environ.pop(key,None)
for old,name in [(True,'before'),(False,'after')]:
    Path(name+'.inc').write_text(code(old))
for tool in ['gen.py','spec.py','pages.py']:
    sp.run([sys.executable,here/tool,'120'],check=True)
Path('common').mkdir()
Path('common/thread.h').write_bytes((here/'pin.in').read_bytes())
buf=(gpu/'video_core/buffer_cache/buffer_cache.cpp').read_text()
a=buf.index('        // Large streaming requests')
b=buf.index('        return staging.buffer;',buf.index('struct HostCopy',a))
body=buf[a:b].replace('if (split121','if (split && split121').replace('boost::container::small_vector','GroupVec')
Path('f.h').write_text((here/'upload.in').read_text()+body+'return staging.buffer;\n}};\n')
sp.run(['g++','-std=c++20','-pthread','-O3','-I.','-Iv120','-I',gpu,'-I',shim,
        '-DHEADER="spec120.inc"','-DFAST=1',here/'heavy.cpp',shim/'gow3_copy.cpp','-o','case'],check=True)
rng=random.Random(124)
order=list(range(8))
for seed in range(int(sys.argv[2])):
    rng.shuffle(order)
    for mode in order:
        with open(str(mode)+'.csv','a') as f:
            sp.run(['taskset','-c','2,3','./case',str(seed),str(mode)],stdout=f,check=True)
def signature(m):
    with open(str(m)+'.csv') as f:
        return [row[:5]+[row[11]] for row in csv.reader(f)]
base=signature(0)
assert len(base)==335*int(sys.argv[2]) and all(signature(m)==base for m in order)
