// SPDX-License-Identifier: GPL-2.0-or-later
#define R126_RING
#include "pipe.cpp"
struct Verify {
    u64 next=0;
    static void run(void* arg,const u8* data,u32 bytes){
        auto& s=*static_cast<Verify*>(arg);
        const u64 n=s.next++;
        assert(bytes==320+(n%11)*64);
        for(unsigned j=0;j<bytes;j+=64){
            u64 v; memcpy(&v,data+j,8); assert(v==n+j);
        }
    }
};
int main(){
    pin(6);
    Verify sink;
    Vulkan::DrawPipe q(&Verify::run,&sink);
    mt19937 rng(126);
    u64 n=0;
    for(int i=-2;i<64;i++){
        array<int,4> modes{0,1,2,3};
        shuffle(modes.begin(),modes.end(),rng);
        for(int mode:modes){
            auto begin=q.Head(),start=Common::FencedRDTSC(),c=cpu();
            for(int j=0;j<3300;j++,n++){
                u32 bytes=320+(n%11)*64;
                u8* data=q.Begin(bytes+((mode&2)?128:0));
                for(unsigned k=0;k<bytes;k+=64){
                    auto v=n+k;memcpy(data+k,&v,8);
                }
                if(mode&1)q.Commit(bytes);else q.Commit<false>(bytes);
                if(j%24==23)q.Drain(1);
            }
            q.Drain(1);
            auto cost=cpu()-c,elapsed=Common::FencedRDTSC()-start;
            assert(q.Idle() && sink.next==n);
            if(i>=0)cout<<i<<','<<mode<<','<<cost<<','<<elapsed<<','<<q.Head()-begin<<'\n';
        }
    }
}
