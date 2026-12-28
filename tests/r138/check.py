"""Verify the exact applied source sections in a separate host process."""
from pathlib import Path
import subprocess as sp,sys,shutil
out=Path(sys.argv[1]).resolve()
here=Path(__file__).resolve().parent
v=Path('gpu/shadps4/video_core')
core=out/'candidate'/v
vk=core/'renderer_vulkan'
amd=core/'amdgpu'
def extract(s,a,b):
    i=s.index(a);return s[i:s.index(b,i)]
def compile_run(source,name):
    sp.run(['g++','-std=c++20','-O2','-pthread','-I',out,'-I',amd,'-I',vk,'-x','c++','-','-o',out/name],input=source,text=True,check=True)
    sp.run([out/name],check=True,timeout=45)
tracker=out/'candidate/tests/r122/tracker.py'
tracker.parent.mkdir(exist_ok=True,parents=True)
shutil.copy(here.parent/'r122/tracker.py',tracker)
sp.run([sys.executable,tracker],check=True)
for d,n in [('candidate','new'),('baseline','old')]:
    code=(out/d/v/'amdgpu/liverpool.cpp').read_text()
    (out/(n+'loop.inc')).write_text(extract(code,'        curr_qid = -1;','        if (submit_done)'))
(out/'task.inc').write_text(extract((amd/'liverpool.h').read_text(),'    struct Task {','    using CmdBuffer'))
s=(here.parent/'r127/scheduler.h').read_text().replace('struct Schedule {','''#include "gow138_wait.h"
struct Schedule {
    AmdGpu::Poll138 poll138;
    bool backoff138=true;
    std::stop_token stoken;
    void CompleteSubmit134(){assert(num_submits.fetch_sub(1)>0);}''')
s=s.replace('if(current)ready_queues.Publish(id);','ready_queues.Publish(id);').replace('else num_mapped_queues','if(!current)num_mapped_queues')
(out/'scheduler.h').write_text(s)
compile_run((here.parent/'r127/scheduler.cpp').read_text(),'sched')
pool=extract((vk/'vk_pipeline_serialization.cpp').read_text(),'struct PipelineCache::WarmupPool {','\n};')+'\n};'
pool=pool.replace('PipelineCache::WarmupPool','WarmupPool')
push=(out/'baseline'/v/'renderer_vulkan/gow59_push.h').read_text().replace('namespace Vulkan','namespace Old').replace('#pragma once','')
bind=extract((vk/'vk_scheduler.h').read_text(),'    bool NeedGowCompute(', '    Desc61& Descriptor61')
trim=extract((vk/'vk_staging_buffer_pool.cpp').read_text(),'void StagingBufferPool::TrimRing','void StagingBufferPool::PublishStats').replace('StagingBufferPool::','').replace('[this]','[]')
compile_run('''#include <bits/stdc++.h>
#include "gow59_push.h"
using namespace std;
using u32=uint32_t;using u64=uint64_t;
namespace Common {enum class ThreadPriority{Low};void SetCurrentThreadName(const char*){} void SetCurrentThreadPriority(ThreadPriority){}}
#define LOG_ERROR(...) abort()
namespace vk {using Pipeline=unsigned;}
unsigned gow_cs_reused{},gow_cs_seen{},gow_compute{};
struct Buffer {u64 LastTick()const{return 2;}u64 SizeBytes()const{return 64ull<<20;}};
struct LargeBuffer {bool held;u64 last_used_frame,tick;Buffer* buffer;};
struct Block {u64 last_used_frame;Buffer* buffer;};
struct Ring {vector<Block> blocks;size_t current{};};
Ring rings[2];enum class MemoryType {HostUncached};
unsigned frame=400,keep_blocks=2,trimmed=0;
constexpr unsigned RING_IDLE_FRAMES=500,LARGE_IDLE_FRAMES=800,BLOCK_SIZE=1024;
struct {bool IsFree(u64 t){return t<=2;}} scheduler;
namespace Gow118 {unsigned floor_blocks(bool,unsigned n){return n;}}
''' +trim+pool+push+bind+'''
int main(){
    Buffer b;
    vector<LargeBuffer> cache{{true,0,1,&b},{false,0,3,&b},{false,0,1,&b},{false,300,1,&b}};
    TrimLarge(cache,true);assert(cache.size()==3 && cache[0].held && cache[1].tick==3 && cache[2].last_used_frame==300);
    auto& r=rings[0];r.blocks.assign(12,{0,&b});TrimRing(r,true);assert(r.blocks.size()==11);
    r.blocks.resize(2);frame=1000;TrimRing(r,true);assert(r.blocks.size()==2);
    for(bool bg:{false,true}){
        WarmupPool p(2,bg);atomic<unsigned> done{};
        for(int i=0;i<2000;i++)p.Push([&]{++done;return true;});
        p.Wait([]{});assert(done==2000&&p.built==2000&&p.Idle());
    }
    assert(NeedGowCompute(5,true)&&!NeedGowCompute(5,true)&&NeedGowCompute(5,false)&&NeedGowCompute(5,true)&&NeedGowCompute(6,true));
    Old::Push59<unsigned> old;Vulkan::Push59<unsigned> now;
    mt19937 gen(138);array<unsigned,64> d{};
    for(int i=0;i<100000;i++){
        if(i%3)d[gen()%64]=gen();
        unsigned n=(i%7)?256:4*(gen()%65),layout=1+i%3;
        bool eligible=i%29;
        auto a=old.range(layout,d.data(),n,eligible);auto b=now.range(layout,d.data(),n,eligible);
        assert(a.offset==b.offset&&a.size==b.size&&old.size==now.size&&!memcmp(old.bytes,now.bytes,now.size));
    }
    puts("trim, warmup, compute binds, 100000 push ranges OK");
}
''','checks')
