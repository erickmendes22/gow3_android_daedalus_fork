// SPDX-License-Identifier: GPL-2.0-or-later
#include "host140.h"
// Wait durations are synthetic. Count all worker CPU including awake spin.
struct Measured {
    Sink sink;
    atomic<u64> stamp{};
    static void consume(void* ptr,const u8* data,u32 n){
        auto& m=*static_cast<Measured*>(ptr);
        Sink::consume(&m.sink,data,n);
        m.stamp.store(cpu(),memory_order_relaxed);
    }
};
template<class S> static typename S::Task poll(S& s,u64& end) {
    bool again=false;
    while(Common::FencedRDTSC()<end){
        s.poll138.retry=again;
        auto blocked=[&]{return Common::FencedRDTSC()<end;};
        if(again)s.poll138.Arm(s.curr_qid,blocked);
        again=true;
        co_await suspend_always{};
    }
}
int main(int argc,char**argv){
    pin(6);setenv("GOW3_PIPE_SPIN_US","5",1);
    Measured m;
    int w,draws,rel,wait,parks;
    u64 rt,wt;
    mt19937 rng(140);
    puts("w,skew,rep,mode,cpu,wall,worker,probes,parks");
    while(cin>>w>>draws>>rel>>rt>>wait>>wt>>parks)
    for(int skew:{0,1}){
        vector<pair<int,u64>> jobs;
        for(int k:{1,2}){
            int count=k==1?rel:wait,slow=max(1,count/5);
            u64 duration=k==1?rt:wt;
            for(int i=0;i<count;i++)jobs.emplace_back(k,skew&&count>1?
                (i<slow?0.8*duration/slow:0.2*duration/(count-slow)):duration/count);
        }
        for(int rep=-1;rep<atoi(argv[1]);rep++){
            shuffle(jobs.begin(),jobs.end(),rng);
            array<int,7> modes{0,1,2,4,3,7,8};
            shuffle(modes.begin(),modes.end(),rng);
            for(int mode:modes){
                auto run=[&]<class S,class P>(){
                    S s;
                    P pipe(Measured::consume,&m);
                    auto packet=[&](u64 dt,unsigned reason,unsigned spin){
                        auto dst=pipe.Begin(sizeof(Packet));
                        Packet p{++m.sink.issued,Common::FencedRDTSC()+dt};
                        memcpy(dst,&p,sizeof p);
                        pipe.Commit(sizeof p);
                        pipe.Drain(reason,false,spin);
                        assert(m.sink.done==m.sink.issued);
                    };

                    if constexpr(is_same_v<S,Schedule>)s.poll138.adapt140=mode&1;
                    u64 end{};
                    for(int i=0;i<3;i++)s.add(i,poll(s,end));
                    packet(0,1,18);
                    auto c=cpu(),start=Common::FencedRDTSC(),worker=m.stamp.load();
                    for(auto [reason,ns]:jobs)
                        packet(ns,reason,Vulkan::DrawPipe::Budget140(reason==1,mode&(reason==1?2:4)));
                    // One independent timed producer per modeled batch. Nominal
                    // timeout exposure, not a claim about device stall duration.
                    end=Common::FencedRDTSC()+u64(parks)*20000/300;
                    s.run(true);
                    assert(!s.num_submits);
                    if(mode==8)this_thread::sleep_for(1ms);
                    packet(0,1,18);
                    auto elapsed=Common::FencedRDTSC()-start;
                    if(rep>=0)printf("%d,%d,%d,%d,%.6f,%.6f,%.6f,%llu,%llu\n",
                        w,skew,rep,mode,(cpu()-c)/1e6,elapsed/1e6,(m.stamp.load()-worker)/1e6,
                        (unsigned long long)s.poll138.avoided,(unsigned long long)s.poll138.parks);
                };
                if(mode==0 || mode==8)run.template operator()<Reference,Control::DrawPipe>();
                else run.template operator()<Schedule,Vulkan::DrawPipe>();
            }
        }
    }
}
