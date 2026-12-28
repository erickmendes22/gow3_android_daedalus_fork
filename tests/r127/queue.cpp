// SPDX-License-Identifier: GPL-2.0-or-later
#include "scheduler.h"
#define R126_RING
#include "../r126/pipe.cpp"
using VAddr=uint64_t;
struct Cursor {
    u64 head{},done{};
    u64 Head()const{return head;}
    bool Reached(u64 pos)const{return done>=pos;}
};
template<class Pipe> struct State {
    struct PendingWrite {VAddr begin,end;u64 position;};
    vector<PendingWrite> pending_writes;
    VAddr pending_min=~VAddr{},pending_max=0;
    u32 pending_checks=0;
    Pipe* draw_pipe;
    bool constant_ring=true;
    struct Cache {
        bool dirty=false;
        bool IsRegionGpuModified(VAddr,u64){return dirty;}
    } buffer_cache;
    struct Scheduler {
        bool deferred=false;
        bool HasDeferredSignals(){return deferred;}
    } scheduler;
    explicit State(Pipe* p):draw_pipe(p){}
};
template<class Pipe> struct Prior:State<Pipe> {
    using Base=State<Pipe>;
    using Base::Base;using typename Base::PendingWrite;
    using Base::pending_writes;using Base::pending_min;using Base::pending_max;
    using Base::pending_checks;using Base::draw_pipe;
#include "prior.inc"
};
template<class Pipe> struct Current:State<Pipe> {
    using Base=State<Pipe>;
    using Base::Base;using typename Base::PendingWrite;
    using Base::pending_writes;using Base::pending_min;using Base::pending_max;
    using Base::pending_checks;using Base::draw_pipe;
    using Base::constant_ring;using Base::buffer_cache;using Base::scheduler;
#include "current.inc"
};
static void check(){
    Cursor p{64,64};
    Prior<Cursor> prior(&p);
    Current<Cursor> q(&p);
    prior.NotePendingGpuWrite(4096,128);
    assert(!prior.PendingWriteOverlaps(4096,4)); // reproduce pre-commit retirement
    q.TrackWrite127(4096,128,p.Head()+1);
    assert(!q.CanReadCommands(4096,4));
    q.RebaseWrites127(64,128);
    p.done=128;p.head=256;
    assert(!q.CanReadCommands(4220,4) && q.CanReadCommands(4224,4));
    p.done=256;
    assert(q.CanReadCommands(4096,4));
    q.buffer_cache.dirty=true;assert(!q.CanReadCommands(4096,4));q.buffer_cache.dirty=false;
    q.scheduler.deferred=true;assert(!q.CanReadCommands(4096,4));q.scheduler.deferred=false;
    runtime_disabled_optimizations=Gow3Toggle::ConstantRing;assert(!q.CanReadCommands(4096,4));runtime_disabled_optimizations=0;
    q.constant_ring=false;assert(!q.CanReadCommands(4096,4));q.constant_ring=true;
    assert(!q.CanReadCommands(0,4)&&!q.CanReadCommands(2,4)&&!q.CanReadCommands(4,0));
    assert(!q.CanReadCommands((1ull<<39)-4,8)&&!q.CanReadCommands(4,~0ull));
    mt19937 rng(127);
    array<u64,4096> pending{};
    for(int i=0;i<200000;i++){
        if(i%257==0)p.done=p.head;
        unsigned a=rng()%4032,len=1+rng()%64;
        if(i%3==0){
            p.head+=64;
            q.NotePendingGpuWrite(4096+4*a,4*len);
            fill_n(pending.begin()+a,len,p.head);
        } else {
            bool conflict=*max_element(pending.begin()+a,pending.begin()+a+len)>p.done;
            bool safe=q.CanReadCommands(4096+4*a,4*len);
            assert(!conflict||!safe);
            if(p.done==p.head)assert(safe);
        }
        for(size_t j=1;j<q.pending_writes.size();j++)
            assert(q.pending_writes[j-1].end<=q.pending_writes[j].begin);
    }
    cerr<<"pre-commit regression reproduced; wrap, hazards, 200000 operations passed\n";
}
int main(int argc,char**argv){
    check();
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
    mt19937 rng(127);
    u64 sent=0;
    for(int rep=-1;rep<atoi(argv[1]);rep++){
        shuffle(profiles.begin(),profiles.end(),rng);
        for(auto& r:profiles)for(unsigned conflict:{0u,50u,100u}){
            vector<pair<unsigned,unsigned>> groups;
            u64 total=0;
            for(unsigned k=0;k<5;k++){
                auto b=r.bursts[k];
                for(unsigned i=0;i<b.count;i++){
                    groups.emplace_back(k,b.ns/b.count);total+=b.ns/b.count;
                }
            }
            shuffle(groups.begin(),groups.end(),rng);
            assert(groups.size()<=r.draws&&total);
            array<int,5> modes{0,1,3,4,7};shuffle(modes.begin(),modes.end(),rng);
            optional<u64> reference;
            unsigned slots=array<unsigned,3>{16,128,512}[max(rep,0)%3];
            for(int mode:modes){
                Prior<Vulkan::DrawPipe> old(&pipe);Current<Vulkan::DrawPipe> now(&pipe);
                auto& q=sink.batch.q;q.hash=0;
                unsigned draw=0,skip=0,ib=0;
                u64 prefix=0,checksum=0,base=pipe.Head();
                Schedule schedule;
                unsigned next=0;
                auto group=[&](int){
                    unsigned i=next++;
                    auto [kind,duration]=groups[i];
                    prefix+=duration;
                    unsigned end=i+1+(r.draws-groups.size())*prefix/total;
                    while(draw<end){
                        // Synthetic range diversity and constant reads, separate from trace rates.
                        VAddr addr=4096+((draw*73)%slots)*256;
                        if(mode&1)now.TrackWrite127(addr,64,pipe.Head()+1);
                        else old.NotePendingGpuWrite(addr,64);
                        for(int k=0;k<4;k++){
                            VAddr read=4096+((draw*31+k*7)%slots)*256+128;
                            checksum+=(mode&1)?now.PendingWriteOverlaps(read,32):old.PendingWriteOverlaps(read,32);
                        }
                        auto before=pipe.Head();
                        auto* data=pipe.Begin(sizeof(Packet));
                        if((mode&1)&&pipe.Head()!=before)now.RebaseWrites127(before,pipe.Head());
                        Packet packet{sent++,0,3,draw++};
                        memcpy(data,&packet,sizeof packet);pipe.Commit(sizeof packet);
                    }
                    if(kind==1){
                        bool unsafe=(ib++%2?0u:50u)<conflict;
                        now.buffer_cache.dirty=unsafe;
                        if((mode&2) && i+1<groups.size() && !pipe.Idle() && now.CanReadCommands(0x800000,128)){
                            assert(!unsafe);skip++;return;
                        }
                    }
                    pipe.Drain(kind==4?unsigned(Vulkan::DrawPipe::ReasonRasterizer):kind);
                    assert(sink.next==sent);
                };
                // One synthetic resume per group. Queue spacing is a sensitivity
                // variable, independent of region count and measured packet rates.
                int last=array<int,3>{1,7,31}[(max(rep,0)/3)%3];
                bool fast=mode&4;
                auto a=Common::FencedRDTSC(),c=cpu();
                schedule.add(0,schedule.job(0,(groups.size()+1)/2,group),fast);
                schedule.add(last,schedule.job(last,groups.size()/2,group),fast);
                schedule.run(fast);
                assert(next==groups.size());
                auto cost=cpu()-c,wall=Common::FencedRDTSC()-a;
                assert(checksum==0&&draw==r.draws&&pipe.Head()>base&&pipe.Idle()&&sink.next==sent);
                q.SyncRecording();
                if(reference)assert(*reference==q.hash);else reference=q.hash;
                if(rep>=0)printf("%u,%u,%d,%u,%d,%u,%u,%u,%u,%u,%.6f,%.6f\n",
                    r.log,r.window,rep,conflict,mode,r.compiles,r.geometry,slots,ib,skip,cost/1e6,wall/1e6);
            }
        }
    }
}
