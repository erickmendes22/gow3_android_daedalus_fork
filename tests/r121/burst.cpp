#include "cpu.h"
#include "page.h"
#include "common/bit_array.h"
#include "mrt.inc"

#include "draw.inc"
#include <sys/syscall.h>
#include <signal.h>
static constexpr size_t mb=1024*1024;
static char *source,*arena;
#include "video_core/texture_cache/gow121_pages.h"
#include "f.h"
uint64_t runtime_disabled_optimizations=0;
bool filter,splitcopy;
Gow121::Pages occupancy;
#include "sim.inc"
double cpu_us(){timespec t;clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);return t.tv_sec*1e6+t.tv_nsec*1e-3;}
static volatile sig_atomic_t count_fault;
void handler(int, siginfo_t* info,void*) {
 auto offset=uintptr_t(info->si_addr)-uintptr_t(source);
 if(offset>=89*mb||syscall(SYS_mprotect,source+(offset/mb)*mb,mb,3)) _Exit(81);
 count_fault=count_fault+1;
}
static void pin(int c){cpu_set_t m;CPU_ZERO(&m);CPU_SET(c,&m);assert(!sched_setaffinity(0,sizeof m,&m));}
double us(Clock::time_point t){return chrono::duration<double,micro>(Clock::now()-t).count();}
int main(int argc,char**argv){
 setenv("GOW109_SURFACES","1",1);int seed=atoi(argv[1]);
 const bool phases = getenv("R121_PHASES") != nullptr;
 const bool crossover=atoi(argv[2])==-1;
 int mode=atoi(argv[2]);
 bool defer=mode&4;
 mt19937 choices(seed+771);
 array<int,8> order{0,1,2,3,4,5,6,7};
 vector<RenderState> states(512);
 mt19937 mrt_rng(121);
 for(auto& x:states){
    x.num_color_attachments=5;
    for(auto& c:x.color_attachments)c.image_view=1+mrt_rng()%32;
 }
 for(unsigned i=1;i<states.size();i+=2)states[i]=states[i-1];
 Scheduler scheduler{};
 scheduler.is_rendering=true;
 unsigned checks=0;
 filter=crossover || (mode&1);splitcopy=mode&2;setenv("GOW3_COPY_THREADS","2",1);assert(Gow3Copy::Enabled());pin(6);arena=(char*)mmap(nullptr,4096ULL*mb,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
 assert(arena!=MAP_FAILED);assert(madvise(arena,4096ULL*mb,MADV_NOHUGEPAGE)==0);
 Sim a;Draw draw;Work w;mt19937 rng(42),ix(91+seed);
 for(unsigned i=0;i<2048;++i)w.table.Add({16*i,16*i+15});
 mem=(char*)mmap(nullptr,4*mb,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);memset(mem,1,4*mb);use_kernel=true;
 source=(char*)mmap(nullptr,89*mb,3,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);memset(source,12,89*mb);madvise(source,89*mb,MADV_NOHUGEPAGE);
 struct sigaction act{};act.sa_flags=SA_SIGINFO;act.sa_sigaction=handler;sigemptyset(&act.sa_mask);assert(!sigaction(SIGSEGV,&act,nullptr));
 vector<u8> dst(80*mb),src(80*mb,13);Memory memory; Cache cache{&memory};Arena ar{(u64)src.data()};Staging st{dst.data(),0,&dst};
 vector<Q> qs;vector<unsigned>ks;
 int id=100;barrier start(3);binary_semaphore recorded(0),written(0);bool quit=false;size_t bytes=0;int hits=0,rate=0,locked=0;double tdraw=0,tfault=0;
 auto worker=[&](int i){pin(4+i);while(true){start.arrive_and_wait();if(quit)return;
 auto t=Clock::now();
 if(!i){hits=draw(ks);tdraw=us(t);recorded.release();}
 else{locked=0;for(int j=0;j<89;++j){
 ((volatile char*)source)[j*mb+mb-1]=0;
 auto addr=(j*100/89<rate?u64(id-1):u64(9000+j))*mb;
 if((mode&1)&&!occupancy.possible(addr,8))continue;
 lock_guard lk(a.mutex);++locked;atomic_signal_fence(memory_order_seq_cst);
 }tfault=us(t);written.release();}
 }};
 thread pool[]={thread(worker,0),thread(worker,1)};
  a.total_used_memory=4550*M;
 int blocked=0;
 for(int i=1;i<=blocked;++i){a.use(i,128);a.slot_images[i].dirty=a.slot_images[i].info.tiled=true;}
 for(int frame=0;frame<1150;frame++){
 for(int j=0;j<3;++j)a.use(id++,32u);
 auto pre=a.gc_evictions;
 auto collect=[&](){
   for(int k=0;k<4;++k){a.now=100+a.gc_tick/240;a.now8=6400+64*a.gc_tick/240;a.collect();++a.gc_tick;}
 };
 if(frame<480||frame%2!=seed%2){collect();continue;}
 if(crossover){
    // Always maintain occupancy. Only the lookup toggles between batches.
    unsigned slot=((frame-480)/2)%order.size();
    if(slot==0)shuffle(order.begin(),order.end(),choices);
    mode=order[slot];
    defer=mode&4;
    splitcopy=mode&2;
 }
 bytes=(frame/2%10==0?79:frame/2%10==1?39:12)*mb;rate=(frame/3%3)*50;
 vector<Region> copies;for(u64 pos=0;pos<bytes;pos+=4*mb)copies.push_back({pos,(u64)src.data()+pos,min(4*mb,bytes-pos)});
 src[bytes-1]++;
 qs.clear();ks.clear();
 for(int j=0;j<2330;++j){ks.push_back(ix()%64);for(int k=0;k<3;k++){
 u64 p=16*(ix()%100<85?ix()%128:ix()%2048)+ix()%10;qs.push_back({p,p+ix()%5});}}
 // Faulting thread writes only the last byte, never copied by a worker.
 for(int j=0;j<89;++j)((volatile char*)source)[j*mb+mb-1]=0;
 count_fault=0;assert(mprotect(source,89*mb,PROT_READ)==0);
 start.arrive_and_wait();auto t=Clock::now();auto begin=cpu_us();
 cache.upload(copies,st,&ar,splitcopy);
 const auto enqueued = phases ? us(t) : 0.;
 collect();auto freed=a.gc_evictions-pre;
 const auto collected = phases ? us(t) : 0.;
 result=w.check<FAST>(qs);assert(!result);
 const auto queried = phases ? us(t) : 0.;
 for(unsigned j=0;j<(bytes>20*mb?143:24);j++)run<FAST>(152);
 const auto protected_at = phases ? us(t) : 0.;
 auto prior=scans;
 for(const auto& state:states){
    if(defer){
        scheduler.emitted=-1;
        scheduler.begin(state);
    }else{
        auto mask=counted(scheduler.render_state,state);
        auto& previous=scheduler.render_state;
        scheduler.emitted=previous==state||previous.CanContinue(state)?-1:int(mask);
        previous=state;
    }
    checks=checks*31+unsigned(scheduler.emitted);
 }
 assert(scans-prior==(defer?256:512));
 auto before=us(t);Gow3Copy::WaitAsync();auto copied=us(t);recorded.acquire();auto total=us(t);auto cost=cpu_us()-begin;written.acquire();
 assert(count_fault==89 && !memcmp(dst.data(),src.data(),bytes));
 printf("%d,%d,%zu,%lu,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,%d,%.3f,%u,%u,%d",seed,frame,bytes,freed,hits,before,tdraw,tfault,copied-before,total-before,total,rate,locked,cost,scans-prior,checks,mode);
 if (phases) {
    printf(",%.3f,%.3f,%.3f,%.3f,%.3f,%.3f", enqueued, collected-enqueued,
           queried-collected, protected_at-queried, before-protected_at, total-copied);
 }
 putchar('\n');
 }
 quit=true;start.arrive_and_wait();for(auto&t:pool)t.join();
}
