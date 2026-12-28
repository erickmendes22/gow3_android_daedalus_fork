"""Exercise contiguous and sparse production watcher loops with pending readbacks."""
from pathlib import Path
import subprocess,tempfile
CORE=Path(__file__).resolve().parents[2]/'gpu/shadps4/video_core'
def exercise(src):
    with tempfile.TemporaryDirectory() as d:
        exe=Path(d)/'test'
        subprocess.run(['g++','-O3','-std=c++20','-I',CORE,'-I',CORE.parent,'-x','c++','-','-o',exe],input=src,text=True,check=True)
        subprocess.run([exe],check=True)

import unittest


class Overlap(unittest.TestCase):
    def test_permissions(self):
        source = (CORE / 'page_manager.cpp').read_text()
        state = (CORE / 'page_state.h').read_text()
        start = source.index('        auto perms = cached_pages[page]')
        split = source.index('    template <bool track, bool is_read>\n    void UpdatePageWatchersForRegion',start)
        contiguous = source[start:source.index('        if (!rasterizer',start)] + source[source.index('        if constexpr (!is_read)',start):split]
        sparse = source[source.index('        auto perms = cached_pages[base_page',split):source.index('    std::array<PageState',split)]
        exercise(r"""
#include <bits/stdc++.h>
#include "gow119_pages.h"
using namespace std;
using u64=uint64_t; using u8=uint8_t; using s32=int32_t;
namespace Core {
enum MemoryPermission {None=0,Read=1,Write=2};
constexpr MemoryPermission operator|(MemoryPermission x,MemoryPermission y){
    return MemoryPermission(int(x)|int(y));
}
}
#define ASSERT_MSG(x,...) assert(x)
#define RENDERER_TRACE
""" + state[state.index('namespace VideoCore'):] + r"""
using namespace VideoCore;
constexpr u64 PM_PAGE_BITS=12, PM_PAGE_SIZE=4096;
PageState cached_pages[64];
Core::MemoryPermission actual[64];
unsigned calls=0;
void Protect(u64 address,u64 bytes,Core::MemoryPermission perms){
    assert(bytes && address+bytes<=64*4096);
    ++calls;
    fill_n(actual+address/4096,bytes/4096,perms);
}
template<bool track,bool is_read> void contiguous(size_t page,size_t page_end){
""" + contiguous + r"""
struct Mask{
    uint64_t bits;
    bool Get(size_t p){return (bits>>p)&1;}
};
template<bool track,bool is_read> void sparse(Mask mask){
    size_t base_page=0;
    pair<size_t,size_t> start_range{0,1},end_range{63,64};
""" + sparse + r"""
int main(){
    // Matching endpoints must not hide a readable interior page.
    for(unsigned hole=0;hole<=64;++hole){
        for(unsigned j=0;j<64;++j){
            cached_pages[j]={0,u8(j==hole?0:2)};
            actual[j]=cached_pages[j].Perms();
        }
        calls=0;
        contiguous<true,false>(0,64);
        assert(calls==(hole<64 ? 1u : 0u));
        for(unsigned j=0;j<64;++j){
            assert(cached_pages[j].num_write_watchers==1);
            assert(actual[j]==cached_pages[j].Perms());
        }
        contiguous<false,false>(0,64);
        for(unsigned j=0;j<64;++j)assert(actual[j]==cached_pages[j].Perms());
    }
    mt19937_64 rng(121);
    for(unsigned i=0;i<20000;++i){
        auto mask = Mask{(rng()|1ULL|(1ULL<<63)) & ~2ULL};
        array<PageState,64> expected{};
        for(unsigned j=0;j<64;++j){
            expected[j] = {u8(rng()%4),u8(i<2?1:rng()%3)};
            cached_pages[j]=expected[j]; actual[j]=expected[j].Perms();
        }
        auto check=[&]{
            for(unsigned j=0;j<64;++j){
                assert(expected[j].num_write_watchers==cached_pages[j].num_write_watchers);
                assert(expected[j].num_read_watchers==cached_pages[j].num_read_watchers);
                assert(actual[j]==expected[j].Perms());
            }
        };
        calls=0;
        if(i%2) sparse<true,false>(mask); else contiguous<true,false>(0,64);
        for(unsigned j=0;j<64;++j)if(!(i%2)||mask.Get(j))++expected[j].num_write_watchers;
        check();

        if(i<2){
            assert(calls==0);
            contiguous<false,true>(0,64);
            for(auto& x:expected)--x.num_read_watchers;
            check();
        }
        if(i%2)sparse<false,false>(mask);else contiguous<false,false>(0,64);
        for(unsigned j=0;j<64;++j)if(!(i%2)||mask.Get(j))--expected[j].num_write_watchers;
        check();
    }
}
""")

    def test_accounting(self):
        src=(CORE/'buffer_cache/region_manager.h').read_text()
        p=src.index('    void CountWriteFaults(')
        body=src[p:src.index('    void KeepHotPagesModified',p)]
        exercise(r"""
#include <bits/stdc++.h>
#include "common/bit_array.h"
namespace Gow3Stats { std::atomic<uint64_t> tracker_faults{},hot_pages{}; }
struct Tracker {
    Common::BitArray<1024> writeable{},hot{};
    std::array<u8,1024> write_faults{};
    bool active=false;
    bool HotPagesEnabled(){return active;}
    unsigned num_hot=0,HotFaults=2;
    std::chrono::steady_clock::time_point hot_since;
""" + body + r"""
};
int main(){
    std::mt19937 rng(122);
    for(bool active:{false,true}){
        Tracker t;t.active=active;
        uint64_t expected=0;Gow3Stats::tracker_faults=0;
        for(int i=0;i<100000;++i){
            if(i%100==0)for(unsigned j=0;j<1024;++j){
                if(rng()%2)t.writeable.Set(j);else t.writeable.Unset(j);
            }
            unsigned a=rng()%1024,b=std::min<unsigned>(1024,a+1+rng()%1024);
            for(unsigned j=a;j<b;++j)expected+=!t.writeable.Get(j);
            t.CountWriteFaults(a,b);
            assert(Gow3Stats::tracker_faults.load()==expected);
        }
        assert(t.num_hot==(active?1024:0));
    }
}
""")

if __name__=='__main__':
    unittest.main()
