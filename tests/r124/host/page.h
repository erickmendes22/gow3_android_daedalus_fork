#include<bits/stdc++.h>
#include<sys/mman.h>
#include "common/types.h"
#include "video_core/gow119_pages.h"
using namespace std;
namespace Core{enum MemoryPermission{None=0, Read=1, Write=2};constexpr MemoryPermission operator|(MemoryPermission a,MemoryPermission b){return MemoryPermission(int(a)|int(b));}}
#define ASSERT_MSG(x,...) assert(x)
#include "page.inc"
using Clock=chrono::steady_clock;
template<bool fast>__attribute__((noinline))void run(int size){
 update<fast,true>(0,size);update<fast,false>(0,size);
}
