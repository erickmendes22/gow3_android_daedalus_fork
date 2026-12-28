// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <coroutine>
#include <bits/stdc++.h>
#include "gow127_ready.h"
struct Schedule {
    using u64=std::uint64_t;
    u64 resumes127{},fronts127{},queues127{};
    using u32=std::uint32_t;
#define UNREACHABLE_MSG(...) std::abort()
#include "task.inc"
#undef UNREACHABLE_MSG
    static constexpr unsigned NumTotalQueues=57;
    struct Queue {std::mutex m_access;std::queue<Task::Handle> submits;};
    std::array<Queue,NumTotalQueues> mapped_queues{};
    std::array<Task::Handle,NumTotalQueues> active{};
    AmdGpu::ReadyQueues127 ready_queues;
    std::atomic<unsigned> num_submits{},num_commands{};
    unsigned num_mapped_queues=1;
    int curr_qid=-1;
    std::mutex submit_mutex;
    std::condition_variable submit_cv;
    void ProcessCommands(){if(num_commands)--num_commands;}
    void run(bool current){
        if(current){
#include "newloop.inc"
        }else{
#include "oldloop.inc"
        }
    }
    void add(unsigned id,Task task,bool current=true){
        auto& q=mapped_queues[id];
        std::scoped_lock a(q.m_access);
        q.submits.emplace(task.handle);
        std::scoped_lock b(submit_mutex);
        ++num_submits;
        if(current)ready_queues.Publish(id);
        else num_mapped_queues=std::max(id+1,num_mapped_queues);
    }
    template<typename F> Task job(int id,int count,F fn){
        for(int i=0;i<count;i++){
            assert(curr_qid==id);
            fn(i);
            if(i+1<count)co_await std::suspend_always{};
        }
    }
};
