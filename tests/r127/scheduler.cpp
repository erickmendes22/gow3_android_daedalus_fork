// SPDX-License-Identifier: GPL-2.0-or-later
#include "scheduler.h"
using namespace std;
int main(){
    mt19937 rng(127);
    AmdGpu::ReadyQueues127 ready;
    array<bool,57> live{};
    for(int i=0;i<250000;i++){
        int id=rng()%57;
        live[id]=!live[id];
        if(live[id])ready.Publish(id);else ready.Retire(id);
        int cursor=int(rng()%58)-1,expected=-1;
        for(int step=1;step<=57;step++){
            int candidate=(cursor+step)%57;
            if(live[candidate]){expected=candidate;break;}
        }
        assert(ready.Next(cursor)==expected);
    }
    Schedule concurrent;
    array<unsigned,6> seen{};
    atomic<unsigned> done{};
    vector<jthread> producers;
    for(unsigned id=0;id<6;id++)producers.emplace_back([&,id]{
        for(unsigned i=0;i<10000;i++)concurrent.add(id*10,concurrent.job(id*10,3,[&,id,i](int step){
            assert(seen[id]++==3*i+step);
        }));
        ++done;
    });
    while(done<6||concurrent.num_submits)concurrent.run(true);
    producers.clear();
    for(auto count:seen)assert(count==30000);
    assert(concurrent.ready_queues.Next(-1)==-1);
    puts("250000 cursor checks, 60000 submissions, 180000 resumes passed");
    for(int last:{1,7,31,56}){
        vector<double> deltas;
        for(int rep=0;rep<51;rep++){
            array<double,2> times{};
            vector<unsigned> old;
            bool flip=rng()%2;
            for(bool current:{flip,!flip}){
                Schedule s;
                vector<unsigned> trace;trace.reserve(8192);
                for(int id:{0,last})s.add(id,s.job(id,4096,[&,id](int i){trace.push_back(id);}),current);
                s.num_commands=5;
                auto start=chrono::steady_clock::now();
                s.run(current);
                times[current]=chrono::duration<double,milli>(chrono::steady_clock::now()-start).count();
                assert(!s.num_commands && trace.size()==8192);
                if(!old.empty())assert(trace==old);else old=move(trace);
            }
            deltas.push_back(times[0]-times[1]);
        }
        sort(deltas.begin(),deltas.end());
        cout<<"last="<<last<<" median elapsed savings per 8192 resumes (ms) "<<deltas[25]<<'\n';
    }
}
