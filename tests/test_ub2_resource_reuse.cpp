// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_resource_reuse.h"
#include <cassert>
#include <random>
#include <vector>
#include <iostream>
#include <thread>
#include <array>
using Vulkan::Ub2ResourceReuse::FindOrRefresh;
int main(){
    using U=std::uint64_t;
    unsigned calls=0;
    auto check=[&](std::vector<U> t,size_t h,U old,U now,std::optional<size_t> expected,unsigned expected_calls){
        calls=0; auto found=FindOrRefresh(t,h,old,[&]{++calls;return now;});
        assert(found==expected && calls==expected_calls);
    };
    check({},0,0,1,std::nullopt,0);
    check({2,8,9,10},2,2,9,0,0);
    check({7,8,9,10},2,2,9,2,1);
    check({7,8,9,10},2,2,8,0,1);
    check({7,8,9,10},2,2,6,std::nullopt,1);
    check({7,8,9,10},4,8,9,0,0);
    std::mt19937_64 rng(2010833);
    size_t old_queries=0,new_queries=0,old_unnecessary_grows=0,new_unnecessary_grows=0;
    for(unsigned iter=0;iter<100000;++iter){
        std::vector<U> t(rng()%32);for(auto& x:t)x=rng()%128;
        const size_t hint=t.empty()?0:rng()%t.size();const U known=rng()%128,actual=known+(rng()%32);
        auto original_search=[&](size_t a,size_t b)->std::optional<size_t>{for(size_t i=a;i<b;++i)if(t[i]<=known)return i;return std::nullopt;};
        auto original=original_search(hint,t.size());
        if(!original){++old_queries;original=original_search(hint,t.size());}
        if(!original)original=original_search(0,hint);
        auto new_result=FindOrRefresh(t,hint,known,[&]{++new_queries;return actual;});
        bool free=false;for(U tick:t)free|=tick<=actual;
        if(original)assert(t[*original]<=known);else old_unnecessary_grows+=free;
        if(new_result)assert(t[*new_result]<=actual);else new_unnecessary_grows+=free;
        assert(bool(new_result)==free);
    }
    std::atomic<U> completed{0};
    std::array<std::thread,4> publishers;
    for(U i=0;i<publishers.size();++i) publishers[i]=std::thread([&,i]{
        for(U t=1;t<=25000;++t) Vulkan::Ub2ResourceReuse::PublishCompletedTick(completed,t*4+i);
    });
    for(auto& t:publishers)t.join();
    assert(completed.load()==100003);
    Vulkan::Ub2ResourceReuse::PublishCompletedTick(completed,500);
    assert(completed.load()==100003);
    std::cout<<"Concurrent monotonic publication passed\n";
    std::cout<<"100000 randomized states passed\nold_refresh="<<old_queries<<" new_refresh="<<new_queries<<"\nold_unnecessary_growth="<<old_unnecessary_grows<<" new_unnecessary_growth="<<new_unnecessary_grows<<"\n";
}
