#include "runtime_backing_index.h"
#include "common/mali_constant_reuse.h"
#include <algorithm>
#include <array>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <random>
#include <vector>
struct Region { uintptr_t start,end; unsigned physical; };
struct Ubo { uint64_t tick,offset; uint32_t size; std::array<unsigned char,4096> bytes; };
int main(){
    std::vector<Region> regions;
    for(unsigned i=0;i<2048;++i)regions.push_back({0x10000000ull+8192ull*i,0x10001000ull+8192ull*i,i});
    auto index=[&](uintptr_t addr){return size_t(std::lower_bound(regions.begin(),regions.end(),addr,[](const auto& r,uintptr_t a){return r.end<=a;})-regions.begin());};
    RuntimeBackingMemo memo{};uint64_t gen=2;
    auto cached=[&](uintptr_t addr){bool probe=runtime_backing_should_probe(&memo);auto i=probe?runtime_backing_lookup(&memo,gen,addr,regions.size()):regions.size();if(probe)runtime_backing_record(&memo,i<regions.size());if(i==regions.size()){i=index(addr);if(probe&&i<regions.size()&&regions[i].start<=addr)runtime_backing_remember(&memo,gen,addr,regions[i].start,regions[i].end,i);}return i;};
    std::mt19937 rng(2010841);std::vector<uintptr_t> accesses;accesses.reserve(1000000);
    for(unsigned i=0;i<1000000;i++){unsigned r=(i%10<9)?(500+(rng()%4)):(rng()%2048);accesses.push_back(regions[r].start+(rng()%3840));}
    using Clock=std::chrono::steady_clock;
    auto bench=[&](auto&& lookup){auto t=Clock::now();uint64_t sum=0;for(auto a:accesses)sum+=lookup(a);return std::pair{std::chrono::duration<double,std::milli>(Clock::now()-t).count(),sum};};
    auto baseline=bench(index),fast=bench(cached);assert(baseline.second==fast.second);
    for(auto a:accesses)assert(cached(a)==index(a));
    auto old_addr=regions[500].start;assert(cached(old_addr)==500);
    ++gen;assert(runtime_backing_lookup(&memo,gen,old_addr,regions.size())==regions.size());
    regions.erase(regions.begin()+100);++gen;assert(cached(old_addr)==499);assert(cached(old_addr+4096)==index(old_addr+4096));
    RuntimeBackingMemo cold{};
    for(unsigned i=0;i<256;++i)runtime_backing_record(&cold,0);
    for(unsigned i=0;i<1024;++i)assert(!runtime_backing_should_probe(&cold));
    assert(runtime_backing_should_probe(&cold));
    Ubo e{7,256,256,{}};std::array<unsigned char,4096> bytes{};
    assert(Common::MaliConstantReuse::Matches(e,7,bytes.data(),256,256));
    assert(!Common::MaliConstantReuse::Matches(e,8,bytes.data(),256,256));
    assert(!Common::MaliConstantReuse::Matches(e,7,bytes.data(),128,256));
    assert(!Common::MaliConstantReuse::Matches(e,7,bytes.data(),256,512));
    bytes[255]=1;assert(!Common::MaliConstantReuse::Matches(e,7,bytes.data(),256,256));
    std::printf("PASS: 1M VMA lookups, gap/odd generation/remap invalidation, UBO size/tick/alignment/bytes\n");
    std::printf("Synthetic 90%% four-region locality: baseline %.3f ms; memo %.3f ms; %.2fx lookup speed; checksum %llu\n",baseline.first,fast.first,baseline.first/fast.first,(unsigned long long)baseline.second);
}
