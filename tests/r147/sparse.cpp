#include "../../gpu/shadps4/video_core/buffer_cache/gow147_sparse.h"
#include <cassert>
#include <random>
#include <vector>
#include <map>
#include <set>
using U = std::uint64_t;
struct Bind { U resourceOffset, size, memory, memoryOffset, flags; };
constexpr U page=16384;
auto expand(const std::vector<Bind>& v) {
    std::vector<std::vector<U>> out;
    for(auto b:v) for(U i=0;i<b.size;i+=page)
        out.push_back({b.resourceOffset+i,b.memory,b.memoryOffset+i,b.flags});
    return out;
}
int main() {
    Gow147::Slab<U> pool;
    std::map<U,U> limits;
    U id=0;
    auto alloc=[&](U bytes,bool){ limits[++id]=bytes; return id; };
    std::vector<Bind> trace;
    U pos=0;
    for(U n:{2,1,3,1,4}) {
        auto s=pool.Get(n*page,alloc);
        trace.push_back({pos,n*page,s.memory,s.offset,0});
        pos+=n*page;
    }
    auto before=expand(trace);
    Gow147::Compact(trace);
    assert(id==1 && trace.size()==1 && trace[0].size==11*page && expand(trace)==before);
    std::vector<Bind> separate{{0,page,1,0,0},{page,page,2,page,0},{3*page,page,2,2*page,0},
        {4*page,page,2,4*page,0},{5*page,page,2,5*page,1},{6*page,page,0,6*page,1}};
    Gow147::Compact(separate);
    assert(separate.size()==6);
    Gow147::Slab<U> fallback;
    auto f=fallback.Get(page,[&](U n,bool optional){return optional?U{}:alloc(n,false);});
    assert(f.memory && !f.offset && limits.at(f.memory)==page);
    // Long runs of equal-size streaming requests must not generate one
    // Vulkan allocation per request when a previous tail is too small.
    for (U pages : {6,11,16}) {
        Gow147::Slab<U> streaming;
        U start=id;
        std::set<std::pair<U,U>> unique;
        for (unsigned i=0;i<4096;i++) {
            auto s=streaming.Get(pages*page,alloc);
            assert(s.offset+pages*page<=limits.at(s.memory));
            assert(unique.emplace(s.memory,s.offset).second);
        }
        assert(id-start<=1025);
        Gow147::Slab<U> pressure;
        auto part=pressure.Get(pages*page,[&](U bytes,bool optional){return optional?U{}:alloc(bytes,false);});
        assert(part.memory && part.offset==0 && limits.at(part.memory)==pages*page);
    }
    std::mt19937 rng(147);
    std::set<std::pair<U,U>> used;
    for (U i=0;i<11;++i) used.emplace(1,i*page);
    for(int run=0;run<500;++run) {
        trace.clear();
        for(int j=0;j<32;++j) {
            U bytes=(1+rng()%22)*page;
            auto slice=pool.Get(bytes,alloc);
            assert(slice.offset+bytes<=limits.at(slice.memory));
            for(U b=0;b<bytes;b+=page) assert(used.emplace(slice.memory,slice.offset+b).second);
            trace.push_back({pos,bytes,slice.memory,slice.offset,0});
            pos+=bytes+(rng()%5==0?page:0);
        }
        before=expand(trace);
        Gow147::Compact(trace);
        assert(expand(trace)==before);
    }
}
