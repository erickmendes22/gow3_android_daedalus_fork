"""Exercise contiguous and sparse production watcher loops with pending readbacks."""
from test_gow2018_r121 import CORE, exercise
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
        if(i<2)assert(!calls);
        if(i<2){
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
