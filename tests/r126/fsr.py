"""Check the pinned SDK, including all history samples. No shader files in git."""
from pathlib import Path
from collections import Counter
from tempfile import TemporaryDirectory
import random,sys,shutil,subprocess as sp
vk=Path(__file__).resolve().parents[2]/'gpu/shadps4/video_core/renderer_vulkan'
sys.path.insert(0,str(vk))
import gow113_fsr as f
src=Path(sys.argv[1])
data=src.read_bytes() if src.is_file() else b''.join(p.read_bytes() for p in sorted(src.glob('*.spv')))
validator=shutil.which('spirv-val')
checked=0
def validate(blob):
    global checked
    list(f.decode(f.unpack(blob)))
    if validator:
        sp.run([validator,'--target-env','vulkan1.3','--scalar-block-layout','-'],
               input=blob,check=True)
    checked+=1

def footprint(ops):
    # Independent symbolic comparison of both components of each fetch.
    defs={x[2]:x for x in ops if x[0] in (12,43,44,80,81,128)}
    def axis(ref):
        hi=defs[ref]
        lo=defs[hi[-1]]
        pick=defs[lo[-2]]
        assert hi[4]==42 and lo[4]==39 and pick[0]==81
        v,j=pick[3:]
        delta=0
        if v in defs:
            add=defs[v]
            assert add[0]==128
            v=add[3]
            delta=defs[defs[add[4]][3+j]][3]
        return (v,j,delta,lo[-1],hi[-2],lo[1],hi[1],hi[3],lo[3])
    return [[axis(k) for k in defs[x[4]][3:]] for x in [x for x in ops if x[0]==95][1:17]]

with TemporaryDirectory() as tmp:
    tmp=Path(tmp)
    generated=f.generate(data,validate)
    assert checked==105
    (tmp/'gow113_data.inc').write_text(generated)
    (tmp/'check.cpp').write_text('''#include <cstdint>
#include <cstddef>
#include <cassert>
struct Patch{uint64_t sig; size_t n,bound,begin,tail; const uint32_t* ptr; size_t len,mode;};
#include "gow113_data.inc"
int main(){
 unsigned count=0;
 for (auto& p:patches) {
   if (p.mode==5) {
     auto& next=*(&p+1);
     assert(p.sig==next.sig && (next.mode==1 || next.mode==2));
     ++count;
   }
 }
 assert(count==48);
}''')
    sp.run(['g++','-std=c++20',tmp/'check.cpp','-o',tmp/'check'],check=True)
    sp.run([tmp/'check'],check=True)
    sp.run(["g++","-std=c++20","-I",vk,"-I",tmp,Path(__file__).with_name("module.cpp"),"-o",tmp/"module"],check=True)
    payload=bytearray()
    for module in f.modules(data).values():
        w=f.unpack(module)
        if len(w)>3000 and len(w)!=28059:
            for words in (w,f.axis126(w)):
                payload.extend(f.pack([len(words),*words]))
    sp.run([tmp/"module"],input=payload,check=True)
    if not validator: print('spirv-val unavailable, structure and equivalence checks only')
stats=Counter()
for module in f.modules(data).values():
    w=f.unpack(module)
    if len(w)<=3000 or len(w)==28059:continue
    new=f.axis126(w)
    a,b=[list(f.decode(v)) for v in (w,new)]
    assert w[:5]==new[:5] and footprint(a)==footprint(b)
    assert [(x[0],x[1],x[2]) if x[0]==80 else x for x in a if x[0] not in (12,81,128)]==[
        (x[0],x[1],x[2]) if x[0]==80 else x for x in b if x[0] not in (12,81,128)]
    cut=Counter(a)-Counter(b)
    changed={x[2] for x in cut if x[0]==80}
    assert changed <= {x[4] for x in [x for x in a if x[0]==95][1:17]}
    assert all(x[0] in (80,81,128) or (x[0]==12 and x[4] in (39,42)) for x in cut)
    assert not (Counter(b)-Counter(a)) or all(x[0]==80 for x in Counter(b)-Counter(a))
    assert len(a)-len(b)==80
    stats[len(a)-len(b)]+=1
assert stats=={80:48}
print('checked 48 modules, 768 ordered history coordinates, 80 fewer instructions each')
