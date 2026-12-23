#include "gow59_desc.h"
#include <cassert>
#include <vector>
#include <random>
#include <cstdio>
int main(){
 Vulkan::Desc59<uint64_t> d;
 std::vector<uint64_t> old,v;
 uint64_t layout=1,last=0;
 std::mt19937_64 r(59);
 unsigned hits=0;
 for(unsigned n=0;n<1000000;n++){
   if(r()%17==0){d.clear();old.clear();}
   if(r()%7==0)layout=1+r()%5;
   if(r()%9==0)v.resize(r()%530);
   if(!v.empty()&&r()%3==0)v[r()%v.size()]^=1ull<<(r()%64);
   bool eligible=r()%11!=0;
   d.begin();for(auto a:v)d.add(a);
   bool want=eligible&&!v.empty()&&v.size()<=512&&last==layout&&old==v;
   assert(d.same(layout,eligible)==want);
   hits+=want;
   if(eligible&&!v.empty()&&v.size()<=512){old=v;last=layout;}else old.clear();
 }
 d.clear();d.begin();d.add(1u);d.add(2ull);assert(!d.same(1,true));
 for(unsigned bit=0;bit<64;bit++){
   d.begin();d.add(1u);d.add(2ull^(1ull<<bit));assert(!d.same(1,true));
   d.begin();d.add(1u);d.add(2ull);assert(!d.same(1,true));
 }
 printf("1000000 sequencias, %u hits, 128 mutacoes verificadas\n",hits);
}
