import itertools
import struct
import unittest
from test_gow2018_surfaces import load


class Post(unittest.TestCase):
    def test_independent(self):
        g=load()
        for mode,low,dof in itertools.product((*g.MODES, 'native'),'01','01'):
            args=('60',mode,low,'1','off','360p','0','0',dof)
            base=list(g.plan(*args))
            for motion,grain in itertools.product('01','01'):
                edits=list(g.plan(*args,motion,grain))
                self.assertEqual([e for e in edits if e not in base],
                    [e for e in edits if e[0] in (0x346932,0x34728a)])
                self.assertEqual([e for e in edits if e in base],base)
                self.assertEqual(len(edits)-len(base), (motion=='0')+(grain=='0'))
                used=set()
                for addr,old,new in edits:
                    self.assertEqual(len(old),len(new))
                    self.assertTrue(used.isdisjoint(range(addr,addr+len(new))))
                    used.update(range(addr,addr+len(new)))
                    if addr==0x346932:
                        self.assertEqual(new[:2],b'\x90\xe9')
                        self.assertEqual(addr+6+struct.unpack('<i',new[2:])[0],0x347eec)
                    if addr==0x34728a:
                        self.assertEqual(new,bytes.fromhex('c5f057c9c5e857d2c5f857c0'))
        for flags in [('2','1'),('1','-1')]:
            with self.assertRaises(ValueError):
                list(g.plan(*args,*flags))

    def test_sampler_guards(self):
        from pathlib import Path
        import subprocess
        import tempfile
        import shutil
        if not shutil.which("g++"):
            self.skipTest("requires GCC")
        root=Path(__file__).resolve().parents[1]
        with tempfile.TemporaryDirectory() as d:
            exe=Path(d)/'samplers'
            subprocess.run(['g++','-std=c++20','-I',root,'-x','c++','-','-o',exe],check=True,text=True,input=r"""
#include "gpu/shadps4/video_core/texture_cache/gow62_sampler.h"
#include <cassert>
int main(){
    for(int i=0;i<128;i++) for(int max=0;max<4;max++){
        bool ok=Gow62::single_mip(i&1,i&2,i&4,i&8,i&16,i&32,i&64,1,max);
        assert(ok==(i==121 && max>1));
    }
}
""")
            subprocess.run([exe],check=True)
