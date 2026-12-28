// Host operation-count sensitivity. No timer-based wakeups or sleep credits.
#include "scheduler.h"
using namespace std;
struct Bench:Schedule {
    struct Pipe {
        bool busy{};
        unsigned drains{};
        bool DrawPipeIdle() const {return !busy;}
        void DrainDrawPipe(unsigned) {assert(busy);busy=false;++drains;}
    } pipe, *rasterizer=&pipe;
    struct {unsigned reg_array{};} regs;
    struct Wait {
        unsigned remaining{}, checks{}, trigger{};
        Pipe* pipe{};
        bool Test(unsigned) {
            if (++checks==trigger) pipe->busy=true;
            if (remaining) {--remaining;return false;}
            return true;
        }
    };
    unsigned opcode=1, finished{};
    void reference() {
#include "refloop.inc"
    }
#define YIELD_ASC(id) co_yield {}
    template<bool Direct> Task leaf(Wait* wait_reg_mem) {
        if constexpr(Direct) {
#include "direct.inc"
        } else {
#include "reference.inc"
        }
        ++finished;
    }
#undef YIELD_ASC
    template<bool Direct> Task chain(Wait* w,unsigned depth) {
        auto t=depth==1 ? leaf<Direct>(w) : chain<Direct>(w,depth-1);
        t.handle.resume();
        while(!t.handle.done()) {
            co_yield {};
            t.handle.resume();
        }
        t.handle.destroy();
    }
};
static uint64_t ns(){
    timespec t{};clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
    return t.tv_sec*1000000000ull+t.tv_nsec;
}
template<bool Direct> double run(unsigned n,unsigned depth,bool busy=false,bool pause=false){
    Bench s;
    s.poll138.direct=Direct;
    s.backoff138=pause;
    array<Bench::Wait,3> waits{};
    for(unsigned i=0;i<3;i++){
        waits[i]={n/3,0,busy&&i==1?5u:0u,&s.pipe};
        s.add(i,depth?s.chain<Direct>(&waits[i],depth):s.leaf<Direct>(&waits[i]));
    }
    const auto start=ns();
    if constexpr(Direct)s.run(true);else s.reference();
    auto cost=ns()-start;
    assert(s.finished==3 && !s.num_submits);
    for(auto& w:waits)assert(w.checks==n/3+1);
    assert(s.pipe.drains==unsigned(busy));
    for(auto& probe:s.poll138.probes)assert(!probe.blocked);
    if(Direct && n>=30)assert(s.poll138.avoided>0);
    return cost/1e6;
}
// A queue published after both existing fronts have armed must get its
// first turn before they finish, even when publication wraps the cursor.
static void publication(){
    struct Mixed: Schedule {
        bool published{},ran{};
        Task waiter(int id){
            unsigned failures=0;
            while(!ran) {
                assert(failures++<50);
                auto blocked=[this,id]{
                    assert(curr_qid==id);
                    if(!published){
                        published=true;
                        add(1,job(1,1,[this](int){ran=true;}));
                        ++num_commands;
                    }
                    return !ran;
                };
                poll138.Arm(id,blocked);
                co_yield {};
            }
        }
    } s;
    s.add(0,s.waiter(0));s.add(56,s.waiter(56));
    s.run(true);
    assert(s.published&&s.ran&&!s.num_commands&&!s.num_submits);
    for(auto& p:s.poll138.probes)assert(!p.blocked);
}
static void wake(){
    struct CV {
        AmdGpu::Poll138* poll;
        void wait_for(unique_lock<mutex>& lock, chrono::microseconds, function<bool()> changed) {
            assert(lock.owns_lock() && poll->sleeping && !changed());
        }
    };
    AmdGpu::Poll138 p;
    CV cv{&p};
    mutex m;
    p.retry=true;
    for(int i=0;i<513;i++)p.After(0,1,m,cv,[]{return false;});
    assert(!p.sleeping&&p.parks==1);
}
int main(int argc,char** argv){
    publication();wake();
    for(unsigned depth:{0u,1u,3u})for(unsigned n:{0u,3u,6u,9u,30u,3000u}){
        run<false>(n,depth,n>=30,true);
        run<true>(n,depth,n>=30,true);
    }
    for(int j=1;j<argc;++j)for(unsigned depth:{0u,1u}){
        unsigned n=stoul(argv[j]);
        vector<double> diff;
        for(int round=0;round<25;round++){
            double a,b;
            if(round&1){a=run<false>(n,depth);b=run<true>(n,depth);}
            else{b=run<true>(n,depth);a=run<false>(n,depth);}
            diff.push_back(a-b);
        }
        sort(diff.begin(),diff.end());
        cout<<"checks="<<n<<" depth="<<depth<<" CPU median saved ms "<<diff[12]<<"\n";
    }
    puts("register waits, nested resumes and recorder transitions OK");
}
