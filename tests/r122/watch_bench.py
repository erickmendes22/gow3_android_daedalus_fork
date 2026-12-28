"""Replay the retired readback experiment against R120, without enabling it."""
from pathlib import Path
import subprocess as sp,tempfile
root=Path(__file__).resolve().parents[2]
core=Path('gpu/shadps4/video_core')
baseline='7f30ad67150411a3be4e6ff04125ec2bdbb116ba'
def loop(s):
    a=s.index('        auto perms = cached_pages[page]')
    b=s.index('        if (!rasterizer',a)
    c=s.index('        if constexpr (!is_read)',b)
    d=s.index('    template <bool track, bool is_read>\n    void UpdatePageWatchersForRegion',c)
    return 'template<bool track,bool is_read=false> void update(size_t page,size_t page_end){\n'+s[a:b]+s[c:d]
state=(root/core/'page_state.h').read_text()
source=r"""
#include <bits/stdc++.h>
#include <sys/mman.h>
#include "common/types.h"
#include "video_core/gow119_pages.h"
using namespace std;
namespace Core {
enum MemoryPermission { None=0, Read=1, Write=2 };
constexpr MemoryPermission operator|(MemoryPermission x,MemoryPermission y){
 return MemoryPermission(int(x)|int(y));
}
}
#define ASSERT_MSG(x,...) assert(x)
#define RENDERER_TRACE
""" +state[state.index('namespace VideoCore'):]+r"""
using namespace VideoCore;
constexpr size_t PM_PAGE_BITS=12,PM_PAGE_SIZE=4096;
constexpr unsigned N=152;
PageState cached_pages[N];
char* mem;
unsigned protects;
void Protect(u64 addr,u64 len,Core::MemoryPermission p){
 ++protects;
 assert(mprotect(mem+addr,len,int(p))==0);
}
"""
path=core/'page_manager.cpp'
old=sp.check_output(['git','show',baseline+':'+str(path)],cwd=root,text=True)
experimental=old.replace("if ((new_count == 0 && !track) || (new_count == 1 && track)) {",
                         "if ((is_read || perms != Core::MemoryPermission::None) && ((new_count == 0 && !track) || (new_count == 1 && track))) {")
source+='namespace old_impl {\n'+loop(old)+'}\nnamespace next_impl {\n'+loop(experimental)+'}\n'
source+=r"""
template<bool candidate>void sample(unsigned readers,unsigned round){
 for(unsigned i=0;i<N;++i)cached_pages[i]={0,u8(i<readers)};
 assert(mprotect(mem,N*4096,3)==0);
 if(readers)assert(mprotect(mem,readers*4096,0)==0);
 protects=0;
 auto start=chrono::steady_clock::now();
 for(int j=0;j<24;++j){
   if constexpr(candidate){next_impl::update<true>(0,N);next_impl::update<false>(0,N);}
   else{old_impl::update<true>(0,N);old_impl::update<false>(0,N);}
 }
 auto ns=chrono::duration_cast<chrono::nanoseconds>(chrono::steady_clock::now()-start).count();
 assert(protects==48*((readers<N)+(!candidate&&readers>0)));
 for(unsigned i=0;i<N;++i)assert(!cached_pages[i].num_write_watchers&&cached_pages[i].num_read_watchers==(i<readers));
 printf("%u,%u,%u,%u,%ld\n",round,readers,unsigned(candidate),protects,long(ns));
}
int main(){
 mem=(char*)mmap(nullptr,N*4096,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 assert(mem!=MAP_FAILED);memset(mem,1,N*4096);
 for(unsigned k=0;k<600;++k)for(unsigned n:{0,76,152}){
   if(k%2){sample<true>(n,k);sample<false>(n,k);}
   else{sample<false>(n,k);sample<true>(n,k);}
 }
}
"""
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'bench'
    sp.run(['g++','-std=c++20','-O3','-I',root/core.parent,'-x','c++','-','-o',exe],input=source,text=True,check=True)
    sp.run(['taskset','-c','6',exe],check=True)
