// SPDX-License-Identifier: GPL-2.0-or-later
#include <bits/stdc++.h>
#include <sched.h>
#include "after.inc"
#include "old.inc"
#include "pack.h"
uint64_t runtime_disabled_optimizations=0;
using namespace std;
static void pin(int cpu){
    cpu_set_t s;CPU_ZERO(&s);CPU_SET(cpu,&s);
    assert(sched_setaffinity(0,sizeof s,&s)==0);
}
namespace Common {
void SetCurrentThreadName(const char*){pin(7);}
u64 FencedRDTSC(){return chrono::duration_cast<chrono::nanoseconds>(
    chrono::steady_clock::now().time_since_epoch()).count();}
}
namespace Gow3Affinity {enum class Worker{DrawRec};void Apply(Worker){}}
namespace Gow3Threads {int Available(){return 8;}}
#if defined(__x86_64__)
#define COMMON_CPU_RELAX() __builtin_ia32_pause()
#else
#define COMMON_CPU_RELAX() atomic_signal_fence(memory_order_seq_cst)
#endif
#include "pipe.inc"
static u64 cpu(){
    timespec ts;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts);
    return ts.tv_sec*1000000000ull+ts.tv_nsec;
}
struct Burst{unsigned count,ns;};
struct Profile{unsigned log,window,compiles,geometry;double measured;unsigned draws;array<Burst,5> bursts;};
struct Packet{u64 number,deadline;unsigned flags,draw;};
struct Sink{
    u64 next=0;
    PackTest::Batch batch;
    Old::Desc61 old{};
    Vulkan::Desc61 current{};
    array<array<uint32_t,4>,16> defs{};
    template<class D> void record(D& desc,Packet p){
        if(p.draw%12==0)desc.clear();
        desc.begin(defs,true);
        for(unsigned j=0;j<16;j++){
            desc.add(j<10?p.draw:0u);desc.add(j);desc.add(j*2);
            desc.end_write();
        }
        auto delta=desc.finish(defs);
        batch.payload[0][0]=p.draw;
        auto writes=span{batch.writes}.first(16-delta.omitted);
        if(p.flags&1)PackTest::desc<true>(batch.q,writes);
        else PackTest::desc<false>(batch.q,writes);
    }
    static void run(void* arg,const u8* data,u32 bytes){
        auto& s=*static_cast<Sink*>(arg);
        Packet p;assert(bytes==sizeof(p));memcpy(&p,data,bytes);
        assert(p.number==s.next++);
        if(p.flags&2)s.record(s.current,p);else s.record(s.old,p);
        // Sensitivity model only. No delay in the free-running control.
        if(p.deadline)while(Common::FencedRDTSC()<p.deadline)COMMON_CPU_RELAX();
    }
};
#ifndef R126_RING
int main(int argc,char**argv){
    setenv("GOW3_PIPE_SPIN_US","5",1);
    pin(6);
    Sink sink;
    Vulkan::DrawPipe pipe(&Sink::run,&sink);
    vector<Profile> profiles;
    Profile p{};
    while(cin>>p.log>>p.window>>p.compiles>>p.geometry>>p.measured>>p.draws){
        for(auto& b:p.bursts)assert(cin>>b.count>>b.ns);
        profiles.push_back(p);
    }
    assert(!profiles.empty());
    mt19937 rng(126);
    u64 sent=0;
    array<unsigned,6> modes{0,1,2,3,4,7};
    for(int rep=-1;rep<atoi(argv[1]);rep++){
        shuffle(profiles.begin(),profiles.end(),rng);
        for(auto& r:profiles)for(int paced:{0,1,2}){
            vector<pair<unsigned,unsigned>> groups;
            for(unsigned k=0;k<5;k++){
                auto b=r.bursts[k];
                for(unsigned i=0;i<b.count;i++)groups.emplace_back(k,b.ns/b.count);
            }
            shuffle(groups.begin(),groups.end(),rng);
            assert(groups.size()<=r.draws);
            // Scenario 2 has no timed stalls. Distribute actual packet work
            // by wait shares to stress unequal queue depths.
            u64 total=0;
            for(auto [k,d]:groups)total+=d;
            shuffle(modes.begin(),modes.end(),rng);
            optional<u64> reference;
            for(unsigned m:modes){
                auto& q=sink.batch.q;q.hash=0;
                unsigned draw=0;u64 prefix=0;
                auto parked=pipe.parked;
                auto a=Common::FencedRDTSC(),c=cpu();
                for(unsigned i=0;i<groups.size();i++){
                    auto [kind,duration]=groups[i];
                    prefix+=duration;
                    unsigned end=paced==2 && total ?
                        i+1+(r.draws-groups.size())*prefix/total :
                        (i+1)*r.draws/groups.size();
                    while(draw<end){
                        auto* data=pipe.Begin(sizeof(Packet));
                        Packet packet{sent++,paced==1&&draw+1==end ? Common::FencedRDTSC()+duration:0,m,draw++};
                        memcpy(data,&packet,sizeof packet);
                        pipe.Commit(sizeof packet);
                    }
                    pipe.Drain(kind==4?unsigned(Vulkan::DrawPipe::ReasonRasterizer):kind,
                               kind==1 && (m&4));
                    assert(sink.next==sent);
                }
                auto cost=cpu()-c,wall=Common::FencedRDTSC()-a;
                assert(draw==r.draws && pipe.packets==sent);
                q.SyncRecording();
                if(reference)assert(*reference==q.hash);else reference=q.hash;
                if(rep>=0)printf("%u,%u,%d,%d,%u,%u,%u,%.6f,%.6f,%llu\n",
                    r.log,r.window,rep,paced,m,r.compiles,r.geometry,cost/1e6,wall/1e6,
                    (unsigned long long)(pipe.parked-parked));
            }
        }
    }
}
#endif
