// SPDX-License-Identifier: GPL-2.0-or-later
#include <bits/stdc++.h>
#include <sched.h>
#if defined(__linux__)
#include <linux/futex.h>
#include <sys/syscall.h>
#endif
#include "gow138_wait.h"
#include "scheduler.h"
using namespace std;
using u64=uint64_t;using u32=uint32_t;using u8=uint8_t;
#define ASSERT assert
#if defined(__x86_64__)
#define COMMON_CPU_RELAX() __builtin_ia32_pause()
#else
#define COMMON_CPU_RELAX() atomic_signal_fence(memory_order_seq_cst)
#endif
static void pin(int n){
    cpu_set_t s;CPU_ZERO(&s);CPU_SET(n,&s);assert(!sched_setaffinity(0,sizeof s,&s));
}
static u64 cpu(){timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1000000000ull+t.tv_nsec;}
namespace Common {
void SetCurrentThreadName(const char*){pin(7);}
u64 FencedRDTSC(){return chrono::duration_cast<chrono::nanoseconds>(chrono::steady_clock::now().time_since_epoch()).count();}
}
namespace Gow3Affinity {enum class Worker{DrawRec};void Apply(Worker){}}
namespace Gow3Threads {int Available(){return 8;}}
#include "baseline.inc"
#include "candidate.inc"
struct Packet{u64 seq,deadline;};
struct Sink{
    u64 issued=0,done=0;
    static void consume(void* ptr,const u8* data,u32 n){
        auto& s=*static_cast<Sink*>(ptr);Packet p;assert(n==sizeof p);memcpy(&p,data,n);
        while(Common::FencedRDTSC()<p.deadline)COMMON_CPU_RELAX();
        assert(++s.done==p.seq);
    }
};
struct Fence {bool release;u32 source_queue;u64 address;unsigned num_bytes;};
static void safety(){
    using AmdGpu::Batch138;
    deque<Fence> f{{true,1,4096,8}};
    assert(!Batch138(f,1,4100,4)&&!Batch138(f,0,4104,4)&&Batch138(f,1,4104,4));
    f[0].release=false;assert(!Batch138(f,1,4104,4));
    f.assign(4,{true,1,4096,8});assert(!Batch138(f,1,4104,4));
    AmdGpu::Poll138 p;mutex mu;condition_variable_any cv;
    p.retry=true;
    for(int i=0;i<1024;i++)p.After(0,3,mu,cv,[]{return false;});
    assert(!p.parks);
    p.After(1,3,mu,cv,[]{return true;});assert(!p.parks);
    for(int i=0;i<512;i++)p.After(i%2,3,mu,cv,[]{return false;});
    assert(p.parks==1);
    p.retry=false;p.After(1,3,mu,cv,[]{return false;});assert(!p.streak);
}
// Sensitivity only: map measured resumes to an equivalent host interval.
// The trace gives counts per 300 batches, not exact blocked durations.
static u64 calibrate(unsigned count){
    Schedule s;
    for(int i=0;i<3;i++)s.add(i,s.job(i,max(1u,count/3),[](int){}),false);
    auto before=Common::FencedRDTSC();
    s.run(false);
    return Common::FencedRDTSC()-before;
}
static Schedule::Task poll(Schedule& s,u64& end,int mode){
    bool again=false;
    while(Common::FencedRDTSC()<end){
        if(mode&4)s.poll138.retry=again;
        const bool armed=(mode&8)&&again;
        auto blocked=[&end]{return Common::FencedRDTSC()<end;};
        if(armed)s.poll138.Arm(s.curr_qid,blocked);
        again=true;
        co_await suspend_always{};
        if(armed)break;
    }
}
int main(int argc,char**argv){
    safety();pin(6);setenv("GOW3_PIPE_SPIN_US","5",1);
    Sink sink;mt19937 rng(138);
    int log,w,draws,compiles,rel,wait;double ms,rel_ns,wait_ns;int retries;
    while(cin>>log>>w>>draws>>compiles>>ms>>rel>>rel_ns>>wait>>wait_ns>>retries){
      vector<u64> samples;
      for(int i=0;i<7;i++)samples.push_back(retries<0 ? 0 : calibrate(retries));
      sort(samples.begin(),samples.end());
      const auto interval=samples[3];
      for(int skew:{0,1}){
        vector<pair<int,u64>> jobs;
        for(int k:{1,2}){
            int count=k==1?rel:wait;double duration=k==1?rel_ns:wait_ns;
            int slow=max(1,count/5);
            for(int i=0;i<count;i++)jobs.emplace_back(k,skew&&count>1?
                (i<slow?0.8*duration/slow:0.2*duration/(count-slow)):duration/count);
        }
        for(int rep=-1;rep<atoi(argv[1]);rep++){
            shuffle(jobs.begin(),jobs.end(),rng);
            array<int,9> modes{0,1,2,3,4,7,15,18,31};shuffle(modes.begin(),modes.end(),rng);
            for(int mode:modes){
                auto run=[&](auto& pipe){
                    Schedule s;u64 end{};
                    if(retries>=0)for(int i=0;i<3;i++)s.add(i,poll(s,end,mode),mode&4);
                    // Warm the consumer before measuring a frame.
                    auto* dst=pipe.Begin(sizeof(Packet));Packet warm{++sink.issued,0};
                    memcpy(dst,&warm,sizeof warm);pipe.Commit(sizeof warm);pipe.Drain(1);
                    assert(sink.issued==sink.done);
                    auto c=cpu(),start=Common::FencedRDTSC();
                    for(auto [reason,ns]:jobs){
                        auto dst=pipe.Begin(sizeof(Packet));
                        Packet p{++sink.issued,Common::FencedRDTSC()+ns};
                        memcpy(dst,&p,sizeof p);pipe.Commit(sizeof p);
                        if constexpr(requires{pipe.Drain(1,false,0);})
                            pipe.Drain(reason,false,(mode&reason)?(reason==1?18:((mode&16)?Vulkan::DrawPipe::RegisterSpinUs139:35)):0);
                        else pipe.Drain(reason,false);
                        assert(sink.done==sink.issued);
                    }
                    if(retries>=0){
                        end=Common::FencedRDTSC()+interval;
                        s.run(mode&4);
                        assert(!s.num_submits && s.resumes127>=3);
                    }
                    auto dt=Common::FencedRDTSC()-start,dc=cpu()-c;
                    if(rep>=0)printf("%d,%d,%d,%d,%d,%d,%d,%.4f,%.6f,%.6f,%llu,%llu,%llu\n",
                        log,w,draws,skew,rep,mode,compiles,ms,dc/1e6,dt/1e6,(unsigned long long)pipe.parked,(unsigned long long)interval,(unsigned long long)s.poll138.parks);
                };
                if(!(mode&3)){Baseline::DrawPipe pipe(Sink::consume,&sink);run(pipe);}
                else {Vulkan::DrawPipe pipe(Sink::consume,&sink);run(pipe);}
            }
        }
      }
    }
}
