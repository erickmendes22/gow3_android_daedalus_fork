import struct
import unittest
import tempfile
import subprocess
from pathlib import Path
from test_gow2018_surfaces import load

ROOT = Path(__file__).resolve().parents[1]

class R92(unittest.TestCase):
    def test_reflections_native(self):
        g=load()
        patch=list(g.reflections_off92())
        a,old,new=patch[0]
        self.assertEqual(a+len(old)+struct.unpack('<i',old[2:6])[0],0x253ac6c)
        self.assertEqual((old[-1],new[-1]),(1,0))
        self.assertEqual(old[:-1],new[:-1])
        self.assertEqual([p[0] for p in patch[1:]],[0x34d04f,0x34d17b])
        for a,old,new in patch[1:]:
            self.assertEqual(a+5+struct.unpack('<i',old[1:])[0],0x338210)
            self.assertEqual(new,bytes.fromhex('0f1f440000'))
        for res in ('720p','540p','360p'):
            for ao in ('0','1'):
                writes=list(g.plan('60',res,'1','1','sun','360p','0',ao))+patch
                self.assertIn((0x34749c,bytes.fromhex('8b4348'),bytes.fromhex('31c090')),writes)
                end=0
                for a,old,new in sorted(writes):
                    self.assertGreaterEqual(a,end)
                    self.assertEqual(len(old),len(new))
                    end=a+len(new)

    def test_scissors_and_visibility_changes(self):
        patch=(ROOT/'tools/android/bionic/gow2018-r92.patch').read_text()
        added='\n'.join(l[1:] for l in patch.splitlines() if l.startswith('+'))
        code=added[added.index('template <typename Scissors>'):added.index('static bool ReadOnly92')]
        with tempfile.TemporaryDirectory() as dr:
            out=str(Path(dr)/'r92')
            subprocess.run(['g++','-std=c++20','-x','c++','-o',out,'-'],check=True,text=True,input='''
#include <cassert>
#include <vector>
using u32=unsigned;
struct Rect { struct {int x,y;} offset; struct {u32 width,height;} extent; };
''' + code + '''
int main() {
    std::vector<Rect> s;
    assert(!Empty92(s,1280,720));
    s.push_back({{1280,0},{10,10}});
    assert(Empty92(s,1280,720));
    s[0].offset.x=1279;
    assert(!Empty92(s,1280,720));
    s[0].extent.width=0;
    assert(Empty92(s,1280,720));
    s.push_back({{0,0},{1,1}});
    assert(!Empty92(s,1280,720));
    s[1].offset.x=-1;
    assert(!Empty92(s,1280,720));
    for(int i=0;i<10000;++i) {
        s[1].offset.x=i%2?1280:1279;
        assert(Empty92(s,1280,720)==bool(i%2));
    }
}''')
            subprocess.run([out],check=True)

    def test_query_guard(self):
        patch=(ROOT/'tools/android/bionic/gow2018-r92.patch').read_text()
        src='\n'.join(l[1:] for l in patch.splitlines() if l.startswith('+'))
        guard=src[src.index('if (strict92 && (combine'):].split('Disable();',1)[0]
        with tempfile.TemporaryDirectory() as dr:
            out=str(Path(dr)/'pred')
            subprocess.run(['g++','-std=c++20','-x','c++','-o',out,'-'],check=True,text=True,input='''
#include <cassert>
#include <map>
#include <vector>
struct Record {
    int frame92=2,serial92=3,begin92=16;
    bool poisoned=false;
    std::vector<int> queries{4};
};
bool eligible(Record& r, bool missing=false, bool combine=false, bool draw_visible=true) {
    const bool strict92=true;
    const int frame92=2,serial92=3,address=16;
    const unsigned NumScratchQwords=8192;
    std::map<int,Record*> records;
    if (!missing) records[24]=&r;
    auto it=records.find(address+8);
''' +guard+'''
        return false;
    }
    return true;
}
int main(){
    Record r;
    assert(eligible(r));
    assert(!eligible(r,true));
    assert(!eligible(r,false,true));
    assert(!eligible(r,false,false,false));
    r.frame92=1; assert(!eligible(r)); r.frame92=2;
    r.serial92=2; assert(!eligible(r)); r.serial92=3;
    r.begin92=12; assert(!eligible(r)); r.begin92=16;
    r.poisoned=true; assert(!eligible(r)); r.poisoned=false;
    r.queries.clear(); assert(!eligible(r));
    r.queries.resize(8193); assert(!eligible(r));
    r.queries.resize(1); assert(eligible(r));
}''')
            subprocess.run([out],check=True)
