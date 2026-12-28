// Host-only recorder placement experiment. Reads draws and descriptor counts
// for matched frames from stdin. No device data or Vulkan calls.
#include <bits/stdc++.h>
#include <sched.h>
using namespace std;
using U=uint64_t;
U ns(clockid_t id=CLOCK_MONOTONIC){timespec t;clock_gettime(id,&t);return t.tv_sec*1000000000ull+t.tv_nsec;}
void pin(int mask){
    cpu_set_t cp;CPU_ZERO(&cp);
    for(int i=0;i<8;++i)if(mask&(1<<i))CPU_SET(i,&cp);
    if(sched_setaffinity(0,sizeof cp,&cp))abort();
}
U work(U x,int n){
    for(int i=0;i<n;i++){ x^=x<<13; x^=x>>7; x^=x<<17; }
    asm volatile("" : "+r"(x));return x;
}
struct Job{int draws,desc;};
struct alignas(64) Gate{
    atomic<int> n{};
    void put(int v){n.store(v,memory_order_release);n.notify_one();}
    void get(int v){int x;while((x=n.load(memory_order_acquire))<v)n.wait(x);}
};
int main(){
    vector<Job> jobs;Job j;while(cin>>j.draws>>j.desc)jobs.push_back(j);
    assert(!jobs.empty());
    pin(64);U start=ns(CLOCK_THREAD_CPUTIME_ID);
    work(1,4000000);double loops=4000000./(ns(CLOCK_THREAD_CPUTIME_ID)-start);
    for(int pressure:{0,1}){
        vector<jthread> background;
        if(pressure)for(int cpu=0;cpu<6;cpu++)background.emplace_back([=](stop_token st){
            pin(1<<cpu);U x=1;
            while(!st.stop_requested()){
                auto end=chrono::steady_clock::now()+chrono::milliseconds(2);
                x=work(x,int(loops*(cpu==5?1150000:650000)));
                this_thread::sleep_until(end);
            }
        });
        const int masks[]={32,48,63,255};
        for(int rep=0;rep<8;rep++)for(int k=0;k<4;k++){
            int mask=masks[(rep+(rep<4?k:3-k))%4];
            Gate a,b,c;U recCpu=0,digest=0;int spots[8]={};
            int count=jobs.size()*2;
            constexpr int chunks=24;
            jthread draw([&]{
                pin(128);U val=1;
                for(int frame=0;frame<count;frame++)for(int i=1;i<=chunks;i++){
                    int seq=frame*chunks+i;a.get(seq);
                    val=work(val,int(loops*4200*jobs[frame%jobs.size()].draws/chunks));
                    b.put(seq);
                }
            });
            jthread rec([&]{
                pin(mask);U val=1;
                for(int frame=0;frame<count;frame++){
                    U t=ns(CLOCK_THREAD_CPUTIME_ID);
                    for(int i=1;i<=chunks;i++){
                        int seq=frame*chunks+i;b.get(seq);
                        val=work(val,int(loops*3300*jobs[frame%jobs.size()].desc/chunks));
                        ++spots[sched_getcpu()];
                        if(i==chunks/2||i==chunks){
                            recCpu=ns(CLOCK_THREAD_CPUTIME_ID)-t;
                            digest=val;c.put(seq);
                        }
                    }
                }
            });
            U val=1;
            for(int frame=0;frame<count;frame++){
                auto t=ns();U wait=0;
                for(int i=1;i<=chunks;i++){
                    int seq=frame*chunks+i;
                    val=work(val,int(loops*4050*jobs[frame%jobs.size()].draws/chunks));
                    a.put(seq);
                    if(i==chunks/2||i==chunks){U w=ns();c.get(seq);wait+=ns()-w;}
                }
                if(frame>=2)cout<<pressure<<" "<<mask<<" "<<rep<<" "<<frame<<" "<<ns()-t<<" "<<wait<<" "<<recCpu<<" "<<digest<<" "<<spots[5]<<" "<<spots[6]+spots[7]<<endl;
            }
        }
    }
}
