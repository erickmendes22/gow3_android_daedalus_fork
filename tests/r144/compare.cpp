// SPDX-License-Identifier: GPL-2.0-or-later
#include "host.h"
#include <linux/futex.h>
#include <sys/syscall.h>
#include "base.inc"
#include "candidate.inc"
#include "gow140_trace.h"
#include <sys/prctl.h>
using namespace AmdGpu;
using VAddr=u64;
static auto nowNs(){return Common::FencedRDTSC();}
static void work(u64 ns){
    const auto t=nowNs()+ns;
    while(nowNs()<t)COMMON_CPU_RELAX();
}
static void waitUntil(u64 ns) {
    timespec ts{long(ns/1000000000),long(ns%1000000000)};
    while(clock_nanosleep(CLOCK_MONOTONIC,TIMER_ABSTIME,&ts,nullptr)==EINTR){}
}
struct Frame {}; struct Scheduler {static inline mutex submit_mutex;};
struct FramePool {
    mutex free_mutex;
    condition_variable free_cv;
    queue<Frame*> free_queue;
    Frame token, *frame=&token,*last_submit_frame=nullptr;
    bool is_reusing_frame=false;
    struct Window {int GetWidth(){return 1;}int GetHeight(){return 1;}} window;
    struct Swap {
        u64 duration{};
        bool Present(int=1,int=1){if(duration)waitUntil(nowNs()+duration);return true;}
        void Recreate(int,int){abort();}
    }swapchain;
    int scheduler=1,blit_tick=1;
    void send(bool early){
        if(early){
#include "present144.inc"
        }else{
#include "present139.inc"
        }
    }
    void acquire(){
        unique_lock lk(free_mutex);
        free_cv.wait(lk,[&]{return !free_queue.empty();});
        assert(free_queue.front()==&token && free_queue.size()==1);
        free_queue.pop();
    }
    barrier<> begin{2},done{2};
    bool early{},stop{};
    u64 cycles{},finish{};
    thread owner;
    FramePool():owner([this]{
        pin(5);prctl(PR_SET_TIMERSLACK,1);
        while(true){
            begin.arrive_and_wait();
            if(stop)return;
            u64 t=cpu();
            send(early);
            finish=nowNs();cycles=cpu()-t;
            done.arrive_and_wait();
        }
    }){}
    ~FramePool(){stop=true;begin.arrive_and_wait();owner.join();}
};
struct Pending {bool release;unsigned source_queue;u64 address;unsigned num_bytes;u64 position;bool interrupt140=true;u64 before140=0;};
enum class PM4ItOpcode{WaitRegMem=2,ReleaseMem=1};
enum class PM4Predicate{PredDisable};
enum class DataSelect{Data64};
template<class T>struct Val{T v{};T Value()const{return v;}};
struct PM4CmdWaitRegMem{
    enum class Engine{Me}; enum class MemSpace{Memory};enum class Function{Equal};
    Val<Engine> engine;Val<MemSpace> mem_space;Val<Function> function;
    struct{Val<PM4Predicate> predicate;}header;
    Val<unsigned> swap;
    unsigned mask=~0u;
    atomic<bool> flag{false};
    template<class T>T Address()const{return 16384;}
    bool Test(int)const{return flag;}
};
struct PM4CmdReleaseMem{
    VAddr dest;Val<DataSelect> data_sel;
    template<class T>T Address()const{return dest;}
};
namespace Gow3Toggle{enum Flag{PendingFenceWaits};bool Disabled(Flag){return false;}}
#define YIELD_ASC(vqid) co_await std::suspend_always{}
struct Packet{u64 cost,seq,label;atomic<bool>* signal;};
struct Sink{
    u64 submitted{},handled{},issued{},writes{},stamp{},digest{};
    void label(u64 tag){
        assert(tag==++writes);digest=digest*100003+tag;
    }
    static void run(void* ptr,const u8* bytes,u32 n){
        Packet p;assert(n==sizeof p);memcpy(&p,bytes,n);
        auto& s=*static_cast<Sink*>(ptr);
        assert(++s.handled==p.seq);
        work(p.cost);
        if(p.label)s.label(p.label);
        if(p.signal)p.signal->store(true,memory_order_release);
        s.stamp=cpu();
    }
};
struct Job{bool release,eligible;u64 cost;bool delayed=false;};
template<class Pipe> struct Replay:Schedule{
    Sink sink;
    Pipe pipe{Sink::run,&sink};
    Replay* rasterizer=this;
    bool allowed=false,labels=true;
    struct{int reg_array;}regs;
    deque<Pending> pending_fences;
    Flow142 flow142{};
    Flow143 flow143{};
    u64 peerNs{}, paid{}, due{}, fiscal{};
    Gate141 gate141{};
    PM4CmdWaitRegMem cmd;
    bool finished=false,respond=true;
    unsigned vqid=0;
    u64 first{},before{},pushed{},eligible{},waited{},completed{},digestBefore{};
    int mode{};
    bool DrawPipeIdle(){return pipe.Idle();}
    u64 DrawPipeHead(){return pipe.Head();}
    bool DrawPipeReached(u64 p){return pipe.Reached(p);}
    void DrainDrawPipe(u32 why){pipe.Drain(why,false,why==1?18:6);}
    bool IndependentPoll142(u64 addr){return allowed && addr==16384;}
    bool CanQueueLabel(const PM4CmdReleaseMem&){return true;}
    bool TryPrefix140(u64){abort();}
    bool PendingFenceValue(u64,u32&){return false;}
    bool ForwardRelease86(const PM4CmdWaitRegMem&,Pending,unsigned,u64){return false;}
    void push(u64 ns,u64 tag=0,atomic<bool>* signal=nullptr){
        Packet p{ns,++sink.submitted,tag,signal};
        memcpy(pipe.Begin(sizeof p),&p,sizeof p);pipe.Commit(sizeof p);
    }
    void release(bool extended,bool disjoint){
        PM4CmdReleaseMem release_cmd{disjoint?8192ull:4096ull,{}};
        const void* header=&release_cmd;
        bool queued_label=false, paired143=false;
        if(!DrawPipeIdle()){
            if(extended){
#include "gate144.inc"
            }else{
#include "gate139.inc"
            }
        }
        u64 tag=++sink.issued;
        if(queued_label){
            push(0,tag);
            pending_fences.push_back({true,0,release_cmd.dest,8,pipe.Head()});
            if(paired143)flow143.Published(release_cmd.dest,8,pipe.Head());
            ++pushed;
        }else{
            DrainDrawPipe(1);sink.label(tag);
        }
    }
    Task peer(){
        while(!finished){
            if(due){work(due);paid+=exchange(due,0);}
            if(respond)cmd.flag=true;
            respond=true;
            co_await suspend_always{};
        }
    }
    Task frame(const vector<Job>& jobs,u64 overlap,u64 producer){
        int n=0;
        for(auto j:jobs){
            assert(curr_qid==1);
            assert(!due);
            due=j.release?0:peerNs;
            fiscal+=due;
            assert(producer>=overlap+due);
            work(producer-overlap-due);
            if(!j.release){cmd.flag=false;respond=!j.delayed;}
            push(j.cost+overlap,j.release?++sink.issued:0,j.delayed?&cmd.flag:nullptr);
            work(overlap);
            if(j.release){
                while(!pending_fences.empty()&&pipe.Reached(pending_fences.front().position))
                    pending_fences.pop_front();
                pending_fences.push_back({true,1,4096,8,pipe.Head()});
                release(mode&2,j.eligible);
            }else{
                allowed=j.eligible;
                const void* header=&cmd;
                auto opcode=PM4ItOpcode::WaitRegMem;
                // No pending release may be forwarded to this synthetic external word.
                if(mode&1){
                    switch(opcode){
#include "wait144.inc"
                    default:abort();
                    }
                }else{
                    switch(opcode){
#include "wait139.inc"
                    default:abort();
                    }
                }
                assert(cmd.flag);++completed;
                // If the other queue was not run before retirement it must
                // still perform the same preparation before this dependency.
                if(due)co_await suspend_always{};
                assert(!due);
            }
            if(++n==int(jobs.size()/2)){
                DrainDrawPipe(2);
                first=nowNs();
            }
        }
        DrainDrawPipe(2);
        assert(sink.issued==sink.writes&&sink.handled==sink.submitted);
        finished=true;
    }
};
static void checks(){
    Flow143 g;
    Poll138 poll;
    assert(!g.CanLend(poll,2,1)&&g.CanLend(poll,6,1));
    auto block=[](){return true;};
    poll.Arm(2,block);
    assert(!g.CanLend(poll,6,1));
    Flow142 f;
    assert(!f.Peer(2,1)&&f.Peer(6,1)&&!f.Peer(1,64));
    deque<Pending> p{{true,1,4096,8,10}};
    auto no=[](u64){return false;};
    assert(g.Pair(p,4096,8,10,no));
    assert(!g.Pair(p,4096,4,10,no)&&!g.Pair(p,4100,4,10,no)&&!g.Pair(p,4096,8,11,no));
    p.front().release=false;assert(!g.Pair(p,4096,8,10,no));p.front().release=true;
    g.Published(4096,8,12);
    assert(!g.Pair(p,4096,8,10,no)&&g.Hazard(4096,no)&&g.Hazard(4100,no));
    assert(!g.Hazard(4092,no)&&!g.Hazard(4104,no));
    assert(!g.Hazard(4096,[](u64 pos){return pos==12;})&&!g.end);
    assert(f.Append(p,0,4104,4));
    assert(!f.Append(p,0,4100,4)&&!f.Append(p,0,4096,8));
    assert(!f.Append(p,0,4108,8)&&!f.Append(p,0,1ull<<39,4));
    p[0].release=false;assert(!f.Append(p,0,4104,4));p.clear();
    for(unsigned i=0;i<8;i++)p.push_back({true,0,4096+8*i,8,i+1});
    assert(!f.Append(p,0,8192,8));p.pop_back();assert(f.Append(p,0,8192,8));
    p[3].position=1;assert(!f.Append(p,0,8192,8));
}
int main(){
    checks();pin(6);prctl(PR_SET_TIMERSLACK,1);setenv("GOW3_PIPE_SPIN_US","5",1);
    FramePool pool;
    Replay<Previous::DrawPipe> before;
    Replay<Vulkan::DrawPipe> after;
    string w;int draws,ac,bc,nw,wt,nr,rt,ext,gpu;
    mt19937 rng(139143);
    puts("win,profile,rep,mode,first_us,last_us,total_us,gpucomm_us,drawrec_us,present_us,turns,passed,append,queued,drains,pool_us,writes,digest,lent,caught,pairs,peer_ns");
    while(cin>>w>>draws>>ac>>bc>>nw>>wt>>nr>>rt>>ext>>gpu){
        int count=nw+nr;
        int overlap=max(0,bc-wt-rt)*1000/count;
        int producer=(ac-6*nw-18*nr-300)*1000/count;
        assert(producer>=overlap);
        bool confirm=getenv("CONFIRM144");
        for(int profile: confirm?vector<int>{62,63}:vector<int>{62,63}){
            int reps=confirm?80:16;
            for(int rep=-1;rep<reps;rep++){
                int share=50;
                vector<Job> jobs;
                for(int i=0;i<nw;i++)
                    jobs.push_back({false,i<(nw*ext*share+5000)/10000,u64(wt)*1000/nw,
                        i%3!=0});
                for(int i=0;i<nr;i++)
                    jobs.push_back({true,i<(nr*share+50)/100,u64(rt)*1000/nr});
                shuffle(jobs.begin(),jobs.end(),rng);
                vector<int> modes=confirm ? vector<int>{0,7}:vector<int>{0,3,4,7};
                if(profile==65)modes={0,3,8};
                shuffle(modes.begin(),modes.end(),rng);
                for(int m:modes){
                    auto run=[&](auto& r){
                    r.flow143={};r.due=r.paid=r.fiscal=0;
                    r.peerNs=(producer-overlap)/(profile==63?3:profile==64?6:INT_MAX);
                    r.flow142={};r.mode=m;r.finished=false;r.completed=r.pushed=0;
                    r.pending_fences.clear();r.poll138.Reset();
                    r.push(0);r.DrainDrawPipe(2);
                    assert(r.pipe.Idle());
                    auto d0=r.pipe.drains, w0=r.sink.stamp;
                    r.sink.issued=r.sink.writes=r.sink.digest=0;
                    r.add(1,r.frame(jobs,overlap,producer));r.add(2,r.peer());
                    auto c=cpu(),t=nowNs();
                    r.poll138.adapt140=bool(m&3);r.run(m&3);
                    assert(!r.num_submits && r.completed==unsigned(nw) && r.sink.writes==unsigned(2*nr));
                    auto worker=r.sink.stamp-w0;
                    assert(!r.due && r.paid==r.fiscal && r.paid==r.peerNs*nw);
                    pool.early=bool(m&3);
                    pool.swapchain.duration=profile==0?0:profile==101?100000:250000;
                    if(rep%4!=0)pool.swapchain.duration=0;
                    if(profile==61)pool.swapchain.duration=0;
                    u64 b=nowNs();
                    u64 fence=b+(profile==101?500000:100000);
                    pool.begin.arrive_and_wait();
                    pool.acquire();
                    if(nowNs()<fence)waitUntil(fence);
                    assert(nowNs()>=fence);
                    auto pooltime=nowNs()-b;
                    work(300000);
                    if(m==8)waitUntil(nowNs()+3000000);
                    auto end=nowNs(),a=cpu()-c;
                    pool.done.arrive_and_wait();
                    auto total=max(end,pool.finish);
                    if(rep>=0)cout<<w<<','<<profile<<','<<rep<<','<<m<<','<<(r.first-t)/1000<<','<<(end-t)/1000
                     <<','<<(total-t)/1000<<','<<a/1000<<','<<worker/1000<<','<<pool.cycles/1000
                     <<','<<r.flow142.turns<<','<<r.flow142.passed<<','<<r.flow142.cross+r.flow142.extended
                     <<','<<r.pushed<<','<<r.pipe.drains-d0<<','<<pooltime/1000<<','<<r.sink.writes<<','<<r.sink.digest<<','<<r.flow143.lent<<','<<r.flow143.caught
                     <<','<<r.flow143.paired<<','<<r.paid<<'\n';
                    };
                    if(m&4)run(after);else run(before);
                }
            }
        }
    }
}
