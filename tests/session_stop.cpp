// SPDX-License-Identifier: GPL-2.0-or-later
#include "../cpu/session_stop.h"
#include <array>
#include <thread>
#include <cassert>
#include <cstdio>
#include <ucontext.h>
using namespace std::chrono_literals;
extern "C" unsigned char *session_memory();
extern "C" int session_memory_op(int,uint64_t);
extern "C" void session_memory_delete();
extern "C" unsigned char *session_program();

static constexpr unsigned total=19;
static GowSession::Stop control;
struct Task {
    GowSession::Worker worker{};
    ucontext_t guest{},dispatcher{};
    alignas(16) unsigned char stack[65536]{};
    std::thread thread;
    std::atomic_uint steps{0};
    std::atomic_bool finished{false}, stall{false};
    unsigned id{};
    uint64_t *mem{};
    uint64_t reported{};
    uint64_t root{1};
    static void entry(int number);
    void start(unsigned i,uint64_t *m) {
        id=i; mem=m;
        thread=std::thread([this]{
            assert(!getcontext(&guest));
            guest.uc_stack.ss_sp=stack; guest.uc_stack.ss_size=sizeof(stack);
            guest.uc_link=&dispatcher;
            makecontext(&guest,reinterpret_cast<void(*)()>(&entry),1,id);
            control.join(worker);
            while(!finished.load()) {
                if(steps.load()) {
                    assert(!swapcontext(&dispatcher,&guest));
                    --steps;
                } else if(!stall && control.requested()) {
                    control.boundary(worker,{&guest,stack,sizeof(guest),sizeof(stack),root});
                } else std::this_thread::sleep_for(50us);
            }
            control.leave(worker);
        });
    }
};
static std::array<Task,total> tasks;
void Task::entry(int number) {
    auto& t=tasks[number];
    volatile uint64_t on_stack=number+85;
    uint64_t local=number+18;
    for(;;) {
        local=local*31+on_stack;
        on_stack=local+6;
        t.reported=local ^ *t.mem;
        *t.mem+=on_stack;
        assert(!swapcontext(&t.guest,&t.dispatcher));
        local+=97;
        on_stack=on_stack*13;
        *t.mem+=7;
        t.reported=on_stack ^ *t.mem;
        assert(!swapcontext(&t.guest,&t.dispatcher));
    }
}
using Sample=std::array<uint64_t,total*2>;
static Sample advance(unsigned n) {
    for(auto& t:tasks) t.steps=n;
    Sample sample{};
    for(auto& t:tasks) {
        while(t.steps.load()) std::this_thread::sleep_for(100us);
        sample[t.id*2]=t.reported;
        sample[t.id*2+1]=*t.mem;
    }
    return sample;
}
int main() {
    auto *p=reinterpret_cast<uint64_t*>(session_memory());
    auto pool=[](bool load) noexcept { return session_memory_op(load,1<<20); };
    auto txn=[&](bool load){return control.transact(load,4<<20,2s,pool);};
    assert(txn(false)==ESRCH);
    for(unsigned i=0;i<total;i++) tasks[i].start(i,p+i);
    auto* image=session_program();
    image[8192]=23; image[65535]=47;
    Sample a=advance(3);
    assert(txn(true)==ENOENT);
    assert(!txn(false));
    image[0]=11; image[8192]=9; image[65535]=1;
    const Sample b=advance(1);
    const Sample c=advance(7);
    assert(c!=a && b!=a);
    assert(control.transact(false,1,2s,pool)==ENOSPC);
    assert(control.transact(false,4<<20,2s,[](bool load) noexcept {return session_memory_op(load,0);})==ENOSPC);
    assert(control.transact(true,4<<20,2s,[](bool) noexcept {return EBUSY;})==EBUSY);
    for(auto& t:tasks) assert(*t.mem==c[t.id*2+1]);
    assert(image[8192]==9 && image[65535]==1);
    for(int j=0;j<32;j++) {
        assert(!txn(true));
        assert(image[0]==11 && image[8192]==23 && image[65535]==47);
        image[8192]=0; image[65535]=0;
        for(auto& t:tasks) assert(*t.mem==a[t.id*2+1]);
        assert(advance(1)==b);
        assert(advance(7)==c);
    }
    tasks[0].stall=true;
    std::this_thread::sleep_for(10ms);
    assert(control.transact(true,4<<20,50ms,pool)==ETIMEDOUT);
    tasks[0].stall=false;
    assert(!txn(true));
    assert(advance(1)==b);
    assert(!txn(false));
    assert(advance(7)==c);
    assert(!txn(true));
    assert(advance(7)==c);
    tasks[0].finished=true;
    tasks[0].thread.join();
    assert(txn(true)==ESTALE);
    for(unsigned i=1;i<total;i++) { tasks[i].finished=true; tasks[i].thread.join(); }
    assert(!control.erase());
    session_memory_delete();
    puts("PASS: Linux x86-64 native contexts, 19 workers, stacks + physical RAM, two resume PCs, 32 loops, timeout and stale topology");
}
