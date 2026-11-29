// SPDX-License-Identifier: GPL-2.0-or-later
// Model of separate value-owned deferred closures, preserving command order.
#include <array>
#include <cassert>
#include <cstdint>
#include <functional>
#include <iostream>
#include <random>
#include <vector>
struct Push {std::array<std::uint32_t,32> words; bool operator==(const Push&)const=default;};
struct Device {Push push{};std::vector<std::pair<unsigned,Push>> trace;void Constants(Push p){push=p;}void Descriptors(unsigned d){trace.emplace_back(d,push);}};
int main(){
    Device original,optimized;
    std::vector<std::function<void(Device&)>> pending_old,pending_new;
    std::mt19937 rng(2010834);Push p{};std::uint64_t small=0,large=0;
    for(unsigned i=0;i<100000;++i){
        bool change=i==0||rng()%4==0;if(change)p.words[rng()%32]=rng();unsigned d=rng();
        auto old=[p,change,d](Device& dev){if(change)dev.Constants(p);dev.Descriptors(d);};
        auto only=[d](Device& dev){dev.Descriptors(d);};
        pending_old.emplace_back(old);large+=sizeof(old);
        if(change){auto both=[p,only](Device& dev){dev.Constants(p);only(dev);};small+=sizeof(both);pending_new.emplace_back(both);}
        else{small+=sizeof(only);pending_new.emplace_back(only);}
    }
    for(const auto& f:pending_old)f(original);
    for(const auto& f:pending_new)f(optimized);
    assert(original.trace==optimized.trace);
    assert(small<large);
    std::cout<<"100000 deferred command sequences equivalent; model captured bytes "<<large<<" -> "<<small<<"\n";
}
