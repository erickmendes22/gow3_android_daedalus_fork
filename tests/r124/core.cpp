// SPDX-License-Identifier: GPL-2.0-or-later
#include <bits/stdc++.h>
#include "video_core/buffer_cache/gow124_upload.h"
#include "before.inc"
#include "after.inc"
using namespace std;
struct Copy { uint64_t srcOffset,dstOffset,size; };
struct Write { uint64_t words[8]; };
using Layout=array<uint32_t,4>;
using Payload=array<uint64_t,3>;
using Push=array<uint32_t,32>;
struct Draw {
    unsigned program,targets;
    array<Payload,16> words;
    Push push;
};
using namespace Vulkan;
void oracle(){
    mt19937 rng(124);
    BarrierTracker t;
    vector<pair<AddressRange,Access>> refs;
    for(int i=0;i<400000;++i){
        if(rng()%83==0){refs.clear();t.Clear();}
        AddressRange a{(rng()%5)*32+1,rng()%8192,0};
        a.range_end=a.range_start+rng()%700;
        auto k=rng()%2?Access::Write:Access::Read;
        assert(t.FindRange(a,k)==any_of(refs.begin(),refs.end(),[&](auto& x){
            return x.second==k&&a.Overlaps(x.first);}));
        if(rng()%2){t.InsertRange(a,k);refs.emplace_back(a,k);}
    }
    Desc61 d; Before::Desc61 b;
    vector<Layout> defs(16);
    for(int i=0;i<100000;i++){
        if(i%19==0)defs[0][0]=rng()%3;
        b.begin(defs,i%127!=0);d.begin(defs,i%127!=0);
        for(int j=0;j<16;++j){
            int n=(i%11==0?1+rng()%9:1+j%3);
            for(int k=0;k<n;++k){unsigned x=rng()%2?j+k:0;b.add(x);d.add(x);}
            b.end_write();d.end_write();
        }
        auto a=b.finish(defs);auto z=d.finish(defs);
        assert(a.omitted==z.omitted&&a.mask==z.mask&&a.comparable==z.comparable&&
               a.saved_words==z.saved_words&&d.key==b.key);
        vector<Copy> c;uint64_t dst=rng()%128,src=1024;
        for(int j=rng()%32;j>0;--j){
            dst+=rng()%3==0?4:0;src+=rng()%9==0?4:0;
            c.push_back({src,dst,4});src+=4;dst+=4;
        }
        auto old=c;Gow124::Compact(c);size_t m=0;
        for(auto x:c)for(unsigned j=0;j<x.size;j+=4){
            assert(old.at(m).srcOffset==x.srcOffset+j&&old[m].dstOffset==x.dstOffset+j);++m;
        }
        assert(m==old.size());
    }
}
template<class Tracker,class Desc,class Constants>
unsigned run(const vector<Draw>& draws,unsigned mode,int repeat){
    Tracker tree;Desc desc;Constants pc;
    array<Layout,16> defs{};
    Push observed{};
    unsigned changed=0,hazards=0,bytes=0,calls=0,regions=0;
    timespec ts{};
    auto now=[&](){clock_gettime(CLOCK_THREAD_CPUTIME_ID,&ts);return ts.tv_sec*1e6+ts.tv_nsec/1000.;};
    auto start=now();
    unsigned i=0;
    for(auto& x:draws){
        if(i%12==0){tree.Clear();desc.clear();pc.clear();}
        auto push=pc.range(x.program,&x.push,sizeof(Push),x.targets==0||x.targets==5);
        memcpy((char*)&observed+push.offset,(const char*)&x.push+push.offset,push.size);
        assert(observed==x.push);
        bytes+=push.size;calls+=push.size!=0;
        desc.begin(defs,true);
        for(auto& words:x.words){
            for(auto v:words)desc.add(v);
            desc.end_write();
        }
        auto delta=desc.finish(defs);
        changed+=16-delta.omitted;
        for(unsigned j=0;j<8;++j){
            uint64_t addr=(x.words[j][0]%128)*4096;
            typename Tracker::Range range{1,addr,addr+4095};
            hazards+=tree.FindRange(range,Tracker::write);
            tree.InsertRange(range,j==0?Tracker::write:Tracker::read);
        }
        if(i%64==0){
            vector<Copy> spans{{0,0,4096},{4096,4096,4096},{8192,16384,8192},{16384,24576,4096}};
            if(mode&8)Gow124::Compact(spans);
            regions+=spans.size();
        }
        ++i;
    }
    auto us=now()-start;
    if(repeat>=0)printf("%d,%d,%zu,%.3f,%u,%u,%u,%u,%u\n",repeat,mode,draws.size(),us,changed,hazards,bytes,calls,regions);
    return changed+hazards+bytes+calls+regions;
}
#define WRAP(N,NS) struct N: NS::BarrierTracker {using Range=NS::AddressRange;static constexpr auto write=NS::Access::Write,read=NS::Access::Read;};
WRAP(OldTree,Before)
WRAP(NewTree,Vulkan)
#ifndef COMBINED
int main(int argc,char**argv){
    oracle();
    mt19937 rng(123);
    unsigned count=argc>1?atoi(argv[1]):2600;
    unsigned churn=argc>2?atoi(argv[2]):2;
    unsigned dirty=argc>3?atoi(argv[3]):0;
    if(!churn||!count||dirty>32)return 2;
    vector<Draw> draws;Draw x{};
    for(unsigned i=0;i<count;++i){
        x.program=1+(i/churn)%16;x.targets=(i/120)%2?5:0;
        for(unsigned j=0;j<16;j++)if(j<10||i%12==0)x.words[j]={rng(),rng(),rng()};
        if(dirty){
            for(unsigned j=0;j<dirty;j++)x.push[(i+j*17)%32]=rng();
        }else if(i%11)x.push[rng()%32]=rng();
        draws.push_back(x);
    }
    vector<unsigned> order{0,1,2,4,8,15};
    for(int r=0;r<101;++r){
        shuffle(order.begin(),order.end(),rng);
        for(unsigned m:order){
            switch(m){
            case 1:run<NewTree,Before::Desc61,Before::Push59<unsigned>>(draws,m,r);break;
            case 2:run<OldTree,Desc61,Before::Push59<unsigned>>(draws,m,r);break;
            case 4:run<OldTree,Before::Desc61,Push59<unsigned>>(draws,m,r);break;
            case 15:run<NewTree,Desc61,Push59<unsigned>>(draws,m,r);break;
            default:run<OldTree,Before::Desc61,Before::Push59<unsigned>>(draws,m,r);
            }
        }
    }
}
#endif
