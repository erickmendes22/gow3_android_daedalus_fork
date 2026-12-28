"""Host-only ablation of the actual write watcher and registration paths."""
from pathlib import Path
import subprocess as sp
import tempfile

repo = Path(__file__).resolve().parents[2]
core = Path('gpu/shadps4/video_core')
ref = 'c3e49fc3f1ec51ffbf390558e2bed9c22bc3260d'


def source(path, old):
    if old:
        return sp.check_output(['git','show',ref+':'+str(core/path)],cwd=repo,text=True)
    return (repo/core/path).read_text()


def extract(old):
    s = source('page_manager.cpp',old)
    a = s.index('        auto perms = cached_pages[page]')
    b = s.index('        if (!rasterizer',a)
    c = s.index('        if constexpr (!is_read)',b)
    d = s.index('    template <bool track, bool is_read>\n    void UpdatePageWatchersForRegion',c)
    reg = source('texture_cache/texture_cache.cpp',old)
    i = reg.index('[this, image_id](u64 page)',reg.index('void TextureCache::RegisterImage'))
    body = reg[reg.index('{',i)+1:reg.index('});',i)]
    return ('template<bool track,bool is_read=false> void update(size_t page,size_t page_end){\n'
            +s[a:b]+s[c:d]+'void add(u64 page,unsigned image_id){'+body+'}\n')


state = source('page_state.h',False)
program = r"""
#include <bits/stdc++.h>
#include <sys/mman.h>
#include "common/types.h"
#include "video_core/gow119_pages.h"
#include "video_core/texture_cache/gow121_pages.h"
using namespace std;
namespace Core {
enum MemoryPermission { None=0, Read=1, Write=2 };
constexpr MemoryPermission operator|(MemoryPermission x,MemoryPermission y){
 return MemoryPermission(int(x)|int(y));
}
}
#define ASSERT_MSG(x,...) assert(x)
#define RENDERER_TRACE
""" + state[state.index('namespace VideoCore'):] + r"""
using namespace VideoCore;
constexpr size_t PM_PAGE_BITS=12,PM_PAGE_SIZE=4096;
constexpr unsigned N=152;
PageState cached_pages[N];
char* mem;
unsigned protects, sets;
void Protect(u64 addr,u64 len,Core::MemoryPermission perm){
 ++protects;
 assert(mprotect(mem+addr,len,int(perm))==0);
}
struct Counted: Gow121::Pages {
 void inserting(u64 p){ ++sets; Gow121::Pages::inserting(p); }
} pages121;
constexpr bool filter121=true;
array<vector<unsigned>,N> page_table;
"""
for name,old in [('baseline',True),('candidate',False)]:
    program += 'namespace '+name+' {\n'+extract(old)+'}\n'
program += r"""
template<int mode> void sample(unsigned readers,unsigned aliases,int round){
 for(unsigned i=0;i<N;++i){
    assert(page_table[i].empty() && !pages121.possible(i<<20,8));
    cached_pages[i]={0,u8(i<readers)};
 }
 assert(mprotect(mem,N*4096,PROT_READ|PROT_WRITE)==0);
 if(readers)assert(mprotect(mem,readers*4096,PROT_NONE)==0);
 protects=sets=0;
 auto start=chrono::steady_clock::now();
 for(unsigned i=0;i<N;++i)for(unsigned j=0;j<aliases;++j){
    if constexpr(mode&2)candidate::add(i,j);else baseline::add(i,j);
 }
 for(int j=0;j<24;++j){
    if constexpr(mode&1){candidate::update<true>(0,N);candidate::update<false>(0,N);}
    else {baseline::update<true>(0,N);baseline::update<false>(0,N);}
 }
 double us=chrono::duration<double,micro>(chrono::steady_clock::now()-start).count();
 for(unsigned i=0;i<N;++i){
    assert(cached_pages[i].num_write_watchers==0 && cached_pages[i].num_read_watchers==(i<readers));
    assert(page_table[i].size()==aliases && pages121.possible(i<<20,8));
    page_table[i].clear(); pages121.emptied(i);
 }
 assert(sets==N*((mode&2)?1:aliases));
 assert(protects==48*((readers<N)+(!(mode&1)&&readers>0)));
 printf("%d,%u,%u,%d,%u,%u,%.3f\n",round,readers,aliases,mode,protects,sets,us);
}
int main(){
 mem=(char*)mmap(nullptr,N*4096,3,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
 assert(mem!=MAP_FAILED);memset(mem,1,N*4096);
 for(auto& bucket:page_table)bucket.reserve(8);
 mt19937 gen(121);
 array<void(*)(unsigned,unsigned,int),4> variants={sample<0>,sample<1>,sample<2>,sample<3>};
 for(int round=0;round<300;++round)for(auto n:{0u,N/2,N})for(unsigned aliases:{1u,8u}){
    shuffle(variants.begin(),variants.end(),gen);
    for(auto f:variants)f(n,aliases,round);
 }
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'overlap'
    sp.run(['g++','-std=c++20','-O3','-I',repo/core.parent,'-x','c++','-','-o',exe],
           input=program,text=True,check=True)
    sp.run(['taskset','-c','6',exe],check=True)
