"""Host checks for the fast paths. Requires g++ and Linux, no APK or GPU."""
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
GPU = ROOT / 'gpu/shadps4'
V = GPU / 'video_core'


class Regression119(unittest.TestCase):
    def test_fast_paths(self):
        source = (V / 'page_manager.cpp').read_text()
        # Exercise the production loop with the optional path toggled. Record
        # the exact protection calls without requiring a guest address space.
        start = source.index('        auto perms = cached_pages[page]')
        stop = source.index('    template <bool track, bool is_read>\n    void UpdatePageWatchersForRegion', start)
        loop = source[start:stop]
        loop = loop[:loop.index('        if (!rasterizer')] + loop[loop.index('        if constexpr (!is_read)'):]
        loop = loop.replace('if constexpr (!is_read)', 'if constexpr (fast && !is_read)')
        state = (V / 'page_state.h').read_text()
        program = r"""
#include <array>
#include <cassert>
#include <cstring>
#include <random>
#include <vector>
#include "common/interval_set.h"
#include "video_core/gow119_pages.h"
#include "video_core/buffer_cache/gow119_resident.h"
namespace Core {
enum MemoryPermission { None=0, Read=1, Write=2 };
constexpr MemoryPermission operator|(MemoryPermission a,MemoryPermission b) {
    return MemoryPermission(int(a)|int(b));
}
}
#define ASSERT_MSG(x,...) assert(x)
#define RENDERER_TRACE
""" + state[state.index('namespace VideoCore'):] + r"""
using namespace VideoCore;
constexpr u64 PM_PAGE_BITS=12, PM_PAGE_SIZE=4096;
PageState cached_pages[1024];
std::vector<std::array<u64,3>> calls;
void Protect(u64 addr,u64 length,Core::MemoryPermission p) {
    calls.push_back({addr,length,u64(p)});
}
template<bool fast,bool track,bool is_read=false>
void update(size_t page, size_t page_end) {
""" + loop + r"""
int main() {
    std::mt19937 rng(119);
    for(int k=0;k<20000;++k) {
        unsigned first=rng()%512, last=first+1+rng()%(1024-first);
        for(auto& s:cached_pages) s={u8(rng()%5),u8(rng()%3)};
        if(k%2) std::fill(cached_pages+first,cached_pages+last,PageState{0,0});
        auto before=std::to_array(cached_pages);
        calls.clear();
        update<false,true>(first,last);
        auto after=std::to_array(cached_pages);
        update<false,false>(first,last);
        auto expected=calls;
        calls.clear();
        update<true,true>(first,last);
        assert(!memcmp(after.data(),cached_pages,sizeof(cached_pages)));
        update<true,false>(first,last);
        assert(calls==expected && !memcmp(before.data(),cached_pages,sizeof(cached_pages)));
    }
    Gow119::Resident cache;
    assert(!cache.covers(0,0));
    cache.remember(0,63);
    assert(cache.covers(0,63) && !cache.covers(63,64));
    cache.remember(4096*64,4096*64+1);
    assert(!cache.covers(0,0));
    IntervalList<> ranges;
    for(int i=0;i<600000;++i) {
        u64 a=rng()%16384+(rng()%2)*4096*64, b=a+rng()%96;
        if(i%29==0) ranges.Add({a,b+1});
        bool gap=false;
        ranges.ForEachGap(a,b+1,[&](auto,auto){gap=true;});
        assert(!cache.covers(a,b) || !gap);
        if(!gap) cache.remember(a,b);
    }
}
"""
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / 'regression'
            subprocess.run(['g++', '-std=c++20', '-O2', '-I', GPU,
                            '-x', 'c++', '-', '-o', exe], input=program,
                           text=True, check=True)
            subprocess.run([exe], check=True)
