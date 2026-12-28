#include <bits/stdc++.h>
#include "common/interval_set.h"
#include "video_core/buffer_cache/gow119_resident.h"
using namespace std;
using Clock=chrono::steady_clock;
struct Q{u64 a,b;};
struct Work{
 IntervalList<> table;Gow119::Resident cache;
 template<bool fast> unsigned check(const vector<Q>& stream){
 unsigned count=0;
 for(auto [a,b]:stream){
   if(fast&&cache.covers(a,b))continue;
   bool gap=false;
   table.ForEachGap(a,b+1,[&](auto l,auto r){count+=r-l;gap=true;});
   if(fast&&!gap)cache.remember(a,b);
 }
 return count;
 }
};
volatile unsigned result;
