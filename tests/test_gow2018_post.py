import itertools
import struct
import unittest
from test_gow2018_surfaces import load


class Post(unittest.TestCase):
    def test_surface_and_no_cosmetic_overrides(self):
        g=load()
        self.assertEqual(set(g.MODES), {'720p','540p','480p','424p','360p'})
        self.assertRaises(ValueError, list, g.plan('60','576p','0'))
        for mode,low,dof in itertools.product((*g.MODES, 'native'),'01','01'):
            edits=list(g.plan('60',mode,low,'1','off','360p','0','0',dof,model='3'))
            by_addr={a:new for a,old,new in edits}
            self.assertTrue({0x346932,0x34728a}.isdisjoint(by_addr))
            if mode=='720p':
                self.assertEqual(by_addr[0xcec710],struct.pack('<4I',1280,720,1280,720))
                for i in range(4):
                    self.assertEqual(by_addr[0x10097e0+32*i],struct.pack('<II',640,360))
            used=set()
            for a,old,new in edits:
                self.assertEqual(len(old),len(new))
                self.assertTrue(used.isdisjoint(range(a,a+len(new))))
                used.update(range(a,a+len(new)))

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
