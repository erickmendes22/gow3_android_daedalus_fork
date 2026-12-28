// SPDX-License-Identifier: GPL-2.0-or-later
#include <bits/stdc++.h>
#include "after.inc"
#include "pack.h"
#include "oracle.h"
uint64_t runtime_disabled_optimizations=0;
using namespace PackTest;
double now_us(){
    timespec t;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID,&t);
    return t.tv_sec*1e6+t.tv_nsec/1000.;
}
int main(){
    check();
    Batch batch;
    mt19937 rng(125);
    array<int,8> modes{0,1,2,3,4,5,6,7};
    for(int i=-10;i<201;i++){
        shuffle(modes.begin(),modes.end(),rng);
        for(int m:modes){
            auto t=now_us();
            batch.issue(m);
            auto dt=now_us()-t;
            batch.verify();
            if(i>=0)printf("%d,%.3f,%u\n",m,dt,batch.hits);
        }
    }
}
