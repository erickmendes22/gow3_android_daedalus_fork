// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <cstdio>
#include <pthread.h>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <memory>

namespace GowSession {
struct View {
    void *regs, *stack;
    size_t regs_size, stack_size;
    uint64_t invocation;
    uintptr_t wait_key{}, wait_arg{}, wait_result{},wait_mode{};
};
struct Worker {
    Worker* next{};
    bool asleep{};
    char name[16]{};
    std::atomic<unsigned> reason{};
    View view{};
    uint64_t stopped{},restored{};
};
struct Free { void operator()(void* p) const { std::free(p); } };
using Bytes=std::unique_ptr<unsigned char,Free>;

// The controller must run outside guest threads. All non-CPU components
// must have completed their fallible work before they report success.
// commit() below is deliberately limited to infallible copies.
class Stop {
    struct Entry { View view; size_t offset; };
    struct Image {
        uint64_t topology{};
        size_t count{};
        std::unique_ptr<Entry[]> entries;
        Bytes data;
    } saved;
    Worker *first{};
    std::mutex mu,controller;
    std::condition_variable signal;
    std::atomic<uint64_t> request{0};
    uint64_t topology{}, serial{};
    size_t count{}, parked{};
    bool changed{};

    int stage(Image& tmp,size_t limit) {
        tmp.topology=topology;
        tmp.count=count;
        tmp.entries.reset(new(std::nothrow) Entry[count]);
        if (!tmp.entries) return ENOMEM;
        size_t n=0,i=0;
        for(auto *w=first;w;w=w->next) {
            auto v=w->view;
            if(!v.regs || !v.stack || !v.regs_size || !v.stack_size) return EINVAL;
            if(v.regs_size>limit-n || v.stack_size>limit-n-v.regs_size) return ENOSPC;
            tmp.entries[i++]={v,n};
            n+=v.regs_size+v.stack_size;
        }
        tmp.data.reset(static_cast<unsigned char*>(std::malloc(n)));
        if(!tmp.data) return ENOMEM;
        for(size_t k=0;k<count;k++) {
            const auto& e=tmp.entries[k];
            auto* dst=tmp.data.get()+e.offset;
            std::memcpy(dst,e.view.regs,e.view.regs_size);
            std::memcpy(dst+e.view.regs_size,e.view.stack,e.view.stack_size);
        }
        return 0;
    }
    int compatible() const {
        if(!saved.data) return ENOENT;
        if(saved.topology!=topology || saved.count!=count) return ESTALE;
        size_t i=0;
        for(auto *w=first;w;w=w->next) {
            auto a=saved.entries[i++].view,b=w->view;
            if(a.regs!=b.regs || a.stack!=b.stack || a.regs_size!=b.regs_size ||
               a.stack_size!=b.stack_size || a.invocation!=b.invocation || a.wait_key!=b.wait_key || a.wait_arg!=b.wait_arg || a.wait_result!=b.wait_result || a.wait_mode!=b.wait_mode) return ESTALE;
        }
        return 0;
    }
    void commit() noexcept {
        for(size_t i=0;i<count;i++) {
            const auto& e=saved.entries[i];
            const auto* src=saved.data.get()+e.offset;
            std::memcpy(e.view.stack,src+e.view.regs_size,e.view.stack_size);
            std::memcpy(e.view.regs,src,e.view.regs_size);
        }
    }
public:
    void join(Worker& w) {
        std::lock_guard lk(mu);
        for(auto* p=first;p;p=p->next) if(p==&w) return;
        w.asleep=false; w.restored=0; w.view={};
#ifdef __linux__
        pthread_getname_np(pthread_self(),w.name,sizeof(w.name));
#endif
        w.next=first; first=&w; ++count; ++topology;
        changed=true; signal.notify_all();
    }
    void leave(Worker& w) {
        std::lock_guard lk(mu);
        Worker **p=&first;
        while(*p && *p!=&w) p=&(*p)->next;
        if(!*p) return;
        *p=w.next; --count; ++topology;
        changed=true; signal.notify_all();
    }
    void sleep(Worker& w,View v) {
        std::lock_guard lk(mu);
        w.view=v; w.asleep=true;
        if(requested()) { ++parked; signal.notify_all(); }
    }
    bool wake(Worker& w) {
        std::lock_guard lk(mu);
        if(!w.asleep) return false;
        if(requested()) --parked;
        w.asleep=false; w.view={};
        bool load=w.restored!=0;
        w.restored=0;
        return load;
    }
    bool requested() const { return request.load(std::memory_order_acquire)!=0; }
    bool boundary(Worker& w,View v) {
        const auto r=request.load(std::memory_order_acquire);
        if(!r) return false;
        std::unique_lock lk(mu);
        if(request.load()!=r || w.stopped==r) return false;
        w.view=v; w.stopped=r; ++parked;
        signal.notify_all();
        signal.wait(lk,[&]{return request.load()!=r;});
        w.view={};
        bool load=w.restored==r; w.restored=0; return load;
    }
    // component must be non-throwing, bounded and must never call into
    // threads stopped by this rendezvous. It owns all non-CPU state.
    template<class Component>
    int transact(bool load,size_t budget,std::chrono::milliseconds timeout,Component component) {
        static_assert(noexcept(component(load)));
        std::unique_lock owner(controller,std::try_to_lock);
        if (!owner) return EBUSY;
        std::unique_lock lk(mu);
        if(requested()) return EBUSY;
        if(!count) return ESRCH;
        if(load && !saved.data) return ENOENT;
        if(load && saved.topology!=topology) return ESTALE;
        changed=false; parked=0;
        for(auto *w=first;w;w=w->next) {
            parked+=w->asleep;
            w->reason.store(0,std::memory_order_relaxed);
        }
        request.store(++serial,std::memory_order_release);
        const bool ready=signal.wait_for(lk,timeout,[&]{return changed || parked==count;});
        if(!ready && !changed) {
            for(auto* w=first;w;w=w->next) if(!w->asleep && w->stopped!=serial) {
                unsigned reason=w->reason.load(std::memory_order_relaxed);
                std::fprintf(stderr,"GOW97 state CPU %zu/%zu waiting=%s cause=%s\n",
                    parked,count,w->name,reason==1?"mutex":reason==2?"nested":reason==3?"stack":"no-boundary");
            }
        }
        Image tmp;
        int rc=changed?ESTALE:!ready?ETIMEDOUT:load?compatible():stage(tmp,budget);
        if(!rc) rc=component(load);
        if(!rc) {
            if(load) {
                commit();
                for(auto* w=first;w;w=w->next) w->restored=serial;
            }
            else saved=std::move(tmp);
        }
        request.store(0,std::memory_order_release);
        signal.notify_all();
        return rc;
    }
    int erase() {
        std::lock_guard lk(mu);
        if(requested()) return EBUSY;
        saved=Image{};
        return 0;
    }
};
}
