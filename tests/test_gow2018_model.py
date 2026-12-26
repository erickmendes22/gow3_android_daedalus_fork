"""Exercise both packed model selection paths, without loading a guest binary."""
import itertools
import platform
import shutil
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path
from test_gow2018_surfaces import load


class Geometry(unittest.TestCase):
    def test_pair(self):
        g=load()
        with self.assertRaises(ValueError):
            list(g.plan("60","720p","1",model="4"))
        for resolution,level in itertools.product((*g.MODES,'native'),("1","2","3")):
            base=list(g.plan("60",resolution,"1"))
            edits=list(g.plan("60",resolution,"1",model=level))
            self.assertEqual([e for e in edits if e in base], base)
            added=[e for e in edits if e not in base]
            if level == "3":
                site,old,new=added.pop()
                self.assertEqual((site,len(old),len(new)),(0x2fc9bc,97,97))
                mul=new.index(bytes.fromhex("c5e25c1d"))
                self.assertEqual(site+mul+8+struct.unpack_from("<i",new,mul+4)[0],0xcedc20)
            a,b=added
            self.assertEqual((a[0],len(a[2]),b[0],len(b[2])),(0x2fd43d,59,0x2ffef8,48))
            self.assertEqual(struct.unpack_from("<i",b[2],28)[0]+0x2fff18,g.LOD_SCALES[level][0])
            for addr,old,new in (a,b):
                self.assertEqual(len(old),len(new))
                self.assertEqual(new[0],0xe8)
                self.assertEqual(addr+5+struct.unpack_from("<i",new,1)[0],0x2fd44c)

    @unittest.skipUnless(platform.machine()=="x86_64" and shutil.which("g++") and
                         Path("/proc/cpuinfo").exists() and " avx " in Path("/proc/cpuinfo").read_text(),
                         "requires x86-64 AVX")
    def test_actual_machine_code(self):
        g=load()
        for level in ("1","2","3"):
            with tempfile.TemporaryDirectory() as d:
                p=Path(d)
                a,b=list(g.model_lod(level))
                bias,scale=g.LOD_SCALES[level]
                for name,edit in (("a",a),("b",b)):
                    (p/name).write_bytes(edit[2])
                # Use two ABI adapters and synthetic continuation points at
                # the actual relative branch destinations. Both entry points
                # share the same helper as in the packaged code.
                (p/'test.S').write_text(f"""
.intel_syntax noprefix
.text
.macro entry name,target
.global \\name
\\name:
 mov rax,rdi
 mov ecx,esi
 lea rsi,[rcx+rcx*2]
 vmovaps xmm1,xmm0
 jmp \\target
.endm
entry one,first
entry two,second
first:
.incbin "a"
mov eax,edx
ret
.org first+0x174
mov eax,-1
ret
.org first+0x2abb
second:
.incbin "b"
mov eax,edx
ret
.org second+0x199
mov eax,-1
ret
.org first+{bias-0x2fd43d}
.float {scale}
.section .note.GNU-stack,"",@progbits
""")
                (p/'main.cpp').write_text(r"""
#include <cassert>
#include <cmath>
#include <cstdint>
struct Row{float lo,hi;uint16_t begin,end;};
static_assert(sizeof(Row)==12);
extern "C" int one(Row*,int,float);
extern "C" int two(Row*,int,float);
int main(){
 Row rows[8];
 for(int n=1;n<=8;n++)for(unsigned mask=0;mask<(1u<<n);mask++){
   for(int j=0;j<n;j++)rows[j]={10.f*j,10.f*(j+1),uint16_t(j*3),uint16_t(j*3+((mask>>j)&1))};
   for(int k=-1;k<=800;k++){
     float d=k/10.f;
     int original=d<0?-1:k/100<n?k/100:n-1;
     int want=original;
     if(original>=0 && original+1<n && ((mask>>original)&3)==3 &&
        d*SCALE>=rows[original+1].lo)want=original+1;
     for(auto fn:{&one,&two}){
       int chosen=fn(rows,n,d);
       assert(chosen==want);
       if(chosen!=original)assert(rows[chosen].begin<rows[chosen].end&&chosen==original+1);
     }
   }
 }
 assert(one(rows,0,1.f)==-1 && two(rows,8,NAN)==-1);
 rows[1].end=0;
 assert(one(rows,2,9.99f)==0 && two(rows,2,9.99f)==0);
}
""".replace('#include <cmath>','#include <cmath>\n#include <initializer_list>'))
                subprocess.run(["g++","-O2",f"-DSCALE={scale}f","main.cpp","test.S","-o","test"],cwd=p,check=True)
                subprocess.run(["./test"],cwd=p,check=True,timeout=12)
