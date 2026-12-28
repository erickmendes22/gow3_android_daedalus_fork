struct Job {int draws,reg,rel,bytes,extensions;};
struct Sink {
    vector<u8> target = vector<u8>(32<<20);
    u64 done{},stamp{};
    static void run(void* ctx,const u8* p,u32 n){
        auto& s=*static_cast<Sink*>(ctx);
        u64 id;memcpy(&id,p,8);assert(id==++s.done);
        memcpy(&s.target[(id*n)%(s.target.size()-n)],p,n);
        if(id==1 || p[8]) s.stamp=cpu();
    }
};
template<class Pipe> void run(int mode,const vector<Job>& jobs){
    u64 prev=0;Sink s;Pipe q(Sink::run,&s);
    vector<u8> src(32<<20,42);
    for(int round=0;round<6;++round)for(auto j:jobs){
        int n=j.bytes;assert(n>8 && n<65536);
        s.done=0;
        auto w=q.drain_cycles, h=q.extended144, a=cpu(), t=Common::FencedRDTSC();
        limit145=h+j.extensions; u64 ready=0;
        for(int i=1;i<=j.draws;i++){
            auto* p=q.Begin(n);
            memcpy(p,&src[(i*n)%(src.size()-n)],n);u64 id=i;memcpy(p,&id,8);p[8]=i==j.draws;
            q.Commit(n);
            if(i==j.draws)ready=Common::FencedRDTSC()-t;
            if(i*j.reg/j.draws!=(i-1)*j.reg/j.draws)q.Drain(0,false,6);
            else if(i*j.rel/j.draws!=(i-1)*j.rel/j.draws)q.Drain(1,false,18);
        }
        q.Drain();auto elapsed=Common::FencedRDTSC()-t, ac=cpu()-a;
        assert(s.done==unsigned(j.draws));
        if(round)printf("%d %.6f %.6f %.6f %.6f %.6f %llu %llu\n",mode,elapsed/1e6,ac/1e6,
            (s.stamp-prev)/1e6,(q.drain_cycles-w)/1e6,ready/1e6,(unsigned long long)(q.extended144-h),(unsigned long long)s.done);
        prev=s.stamp;
    }
}
int main(){
    pin(6);vector<Job> jobs;Job j;while(cin>>j.draws>>j.reg>>j.rel>>j.bytes>>j.extensions)jobs.push_back(j);
    for(int i=0;i<4;i++){
        if(!(i&1)){run<V0::DrawPipe>(0,jobs);run<V1::DrawPipe>(1,jobs);run<V2::DrawPipe>(2,jobs);run<V3::DrawPipe>(3,jobs);}
        else {run<V3::DrawPipe>(3,jobs);run<V2::DrawPipe>(2,jobs);run<V1::DrawPipe>(1,jobs);run<V0::DrawPipe>(0,jobs);}
    }
}
