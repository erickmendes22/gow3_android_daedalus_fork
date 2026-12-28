#pragma once
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <pthread.h>
#include <sched.h>
#include <utility>

namespace Gow116 {
// Only a live synchronous miss may borrow this lane. No deferred draws,
// snapshots of guest memory or queue of pointers into pipeline constructors.
class PairLane {
    std::mutex mutex;
    std::condition_variable cv;
    pthread_t thread{};
    void (*call)(void*) = nullptr;
    void* context = nullptr;
    bool ready = false, stop = false, busy = false;
    static void* run(void* ptr) {
        auto& self = *static_cast<PairLane*>(ptr);
#if defined(__ANDROID__)
        pthread_setname_np(pthread_self(), "GowPair");
        // The caller may be pinned to CPU 6. Keep the helper off GpuComm.
        cpu_set_t mask;
        CPU_ZERO(&mask);
        for (int i=0; i<CPU_SETSIZE; ++i) if (i!=6) CPU_SET(i,&mask);
        if (sched_setaffinity(0,sizeof(mask),&mask)!=0) {
            std::lock_guard lock(self.mutex);
            self.stop=true;
            self.cv.notify_all();
            return nullptr;
        }
#endif
        std::unique_lock lock(self.mutex);
        for (;;) {
            self.cv.wait(lock,[&]{ return self.stop || self.call; });
            if (self.stop) return nullptr;
            lock.unlock();
            self.call(self.context);
            lock.lock();
            self.call=nullptr;
            self.cv.notify_all();
        }
    }
public:
    PairLane() { ready=pthread_create(&thread,nullptr,run,this)==0; }
    ~PairLane() {
        if (!ready) return;
        {
            std::lock_guard lock(mutex);
            stop=true;
            cv.notify_all();
        }
        pthread_join(thread,nullptr);
    }
    template<class Work> bool submit(Work& work) {
        std::lock_guard lock(mutex);
        if (!ready || stop || busy) return false;
        busy=true;
        context=&work;
        call=[](void* arg) { (*static_cast<Work*>(arg))(); };
        cv.notify_one();
        return true;
    }
    bool join() {
        std::unique_lock lock(mutex);
        cv.wait(lock,[&]{return stop || !call;});
        busy=false;
        context=nullptr;
        return !stop;
    }
};

template<class Main, class Alt>
auto paired(bool enabled, Main primary, Alt secondary) {
    if (!enabled) return primary();
    using Clock=std::chrono::steady_clock;
    static PairLane lane;
    long long alt_us=0;
    auto work=[&] {
        const auto t=Clock::now();
        secondary();
        alt_us=std::chrono::duration_cast<std::chrono::microseconds>(Clock::now()-t).count();
    };
    if (!lane.submit(work)) return primary();
    struct Finish {
        PairLane& target;
        bool pending=true;
        ~Finish() { if (pending) target.join(); }
    } finish{lane};
    const auto start=Clock::now();
    auto result=primary();
    const auto end=Clock::now();
    const bool ran=lane.join();
    finish.pending=false;
    const auto us=[](auto d) {return (long long)std::chrono::duration_cast<std::chrono::microseconds>(d).count();};
    if (ran && alt_us+us(end-start)>=2000)
        std::fprintf(stderr,"GOW116 pair main_us=%lld alt_us=%lld join_us=%lld\n",
                     us(end-start),alt_us,us(Clock::now()-end));
    return result;
}
}
