"""Use the exact best-fit search from the applied Vulkan source with mocked completion."""
from pathlib import Path
import subprocess as sp,sys,tempfile
v=Path(sys.argv[1])/'candidate/gpu/shadps4/video_core/renderer_vulkan'
raw=(v/'vk_staging_buffer_pool.cpp').read_text()
fn=raw.split('StagingBufferRef StagingBufferPool::RequestLarge(')[1]
body=fn[fn.index('    const u64 max_size'):fn.index('    if (!best) {')]
code=r"""
#include <algorithm>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <vector>
#include <bit>
using u64=std::uint64_t;
constexpr u64 M=1ull<<20, BLOCK_SIZE=16*M;
namespace Gow118 {bool enabled(){return true;}std::atomic<bool> trim{false};}
struct Buffer{u64 size; u64 SizeBytes()const{return size;}};
struct LargeBuffer{Buffer *buffer;bool held;u64 tick,last_used_frame;};
struct {bool IsFree(u64 t){return t<=100;}} scheduler;
u64 RoundAllocationSize(u64 n){auto step=std::max<u64>(std::bit_floor(n)/4,65536);return (n+step-1)/step*step;}
LargeBuffer* pick(std::vector<LargeBuffer>& cache,u64 size,bool deferred,bool reclaim138){
    u64 frame=600;
""" + body + r"""
    return best;
}
int main(){
    Buffer big{32*M},fit{24*M},tiny{16*M},tooBig{40*M};
    std::vector<LargeBuffer> c{{&big,false,100,480}};
    assert(!pick(c,24*M,false,false));
    assert(pick(c,24*M,false,true)==&c[0]);
    assert(!pick(c,24*M,true,true));
    c[0].held=true;assert(!pick(c,24*M,false,true));
    c[0].held=false;c[0].tick=101;assert(!pick(c,24*M,false,true));
    c[0].tick=100;c[0].last_used_frame=481;assert(!pick(c,24*M,false,true));
    c[0].last_used_frame=480;c.push_back({&fit,false,100,599});
    assert(pick(c,24*M,false,true)==&c[1]);
    Buffer large{120*M}; c={{&large,false,100,599}};
    assert(pick(c,96*M,false,true)==&c[0]);
    for(auto* b:{&big,&fit,&tiny,&tooBig})for(int n=1;n<=64;n++)for(int state=0;state<16;state++){
        c={{b,bool(state&1),u64(state&2?101:99),u64(state&4?599:400)}};
        auto* result=pick(c,n*M,state&8,true);
        if(result){
            assert(!result->held&&result->tick<=100&&b->size>=n*M);
            if((state&8)||n<=16||(state&4))
                assert(b->size<=std::max(n*M+n*M/4,RoundAllocationSize(n*M)));
        }
    }
}
"""
with tempfile.TemporaryDirectory() as temp:
 exe=Path(temp)/'pool'
 sp.run(['g++','-std=c++20','-x','c++','-','-o',exe],input=code,text=True,check=True)
 sp.run([exe],check=True)
print('Passed cold staging reuse, deferred reads, completion, size bounds and best fit')
