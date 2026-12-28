// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <mutex>

namespace Gow140 {
using Word = unsigned long long;
inline Word Now() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

// Scheduler::submit_mutex already serializes both submit calls. Never acquire it
// from a semaphore observer. The trace lock protects only completed records.
struct Entry {
    const char* kind{};
    Word queue{}, prior{}, signal{}, known{}, start{}, finish{};
    Word count{}, bytes{}, first{}, last{}, allocation{};
    int result{};
    Word recorded{}, copied{};
};
inline Entry history[32]{};
inline Word cursor{};
inline std::mutex trace_mutex;

[[noreturn]] inline void Stop(const char* where, int result, Word tick, Word known) {
    std::fprintf(stderr,"GOW140 terminal %s result=%d tick=%llu known=%llu\n",
                 where,result,tick,known);
    std::unique_lock lock(trace_mutex, std::try_to_lock);
    if (lock.owns_lock()) {
        for (Word i=cursor>32?cursor-32:0; i<cursor; ++i) {
            const auto& r=history[i%32];
            std::fprintf(stderr,"GOW140 seq=%llu %s q=%llx prior=%llu signal=%llu knownDraw=%llu "
                "start=%llu finish=%llu count=%llu bytes=%llu range=%llx..%llx mem=%llx result=%d\n",
                i,r.kind,r.queue,r.prior,r.signal,r.known,r.start,r.finish,r.count,r.bytes,
                r.first,r.last,r.allocation,r.result);
        }
    }
    std::abort(); // no consumer may resume or recycle memory on an unconfirmed tick
}
template<class Submit>
inline void Checked(Entry entry, Submit submit) {
    entry.start=Now();
    entry.result=int(submit());
    entry.finish=Now();
    Word seq, previous;
    {
        std::lock_guard lock(trace_mutex);
        seq=cursor++;
        previous=seq?history[(seq-1)%32].finish:0;
        history[seq%32]=entry;
    }
    if (entry.result) Stop(entry.kind,entry.result,entry.signal,entry.known);
    if (entry.recorded && previous && entry.start>=previous && entry.start-previous>=2000000 && !(seq&15))
        std::fprintf(stderr,"GOW140 seq=%llu %s hostGapNs=%llu submitNs=%llu recordedNs=%llu copiedNs=%llu startNs=%llu drawKnown=%llu tick=%llu\n",
                     seq,entry.kind,entry.start-previous,entry.finish-entry.start,entry.recorded,entry.copied,entry.start,entry.known,entry.signal);
}

// Sample write faults without global locks, allocation or logging on the fault path.
static_assert(std::atomic<Word>::is_always_lock_free);
inline std::atomic<Word> protect_ns{}, samples{}, lock_ns{}, change_ns{}, read_ns{}, extend_ns{}, flushes{};
inline std::atomic<Word> counter{};
inline void Report() {
    std::fprintf(stderr,"GOW140 sampledWrites=%llu regionLockNs=%llu stateIncludingProtectionNs=%llu protectNs=%llu "
                 "readNs=%llu extensionNs=%llu readbacks=%llu\n",
                 samples.exchange(0),lock_ns.exchange(0),change_ns.exchange(0),protect_ns.exchange(0),
                 read_ns.exchange(0),extend_ns.exchange(0),flushes.exchange(0));
}
}

// Same-thread observations of exact view reuse, not an alias or liveness proof.
namespace Gow140 {
struct Views {
    Word views[5]{}, tick{};
    unsigned pending{};
    void Observe(Word view, const char* kind) {
        if (!view) return;
        for (unsigned i=0;i<5;++i) {
            if ((pending & (1u<<i)) && views[i]==view) {
                pending &= ~(1u<<i);
                std::fprintf(stderr,"GOW140 attachment tick=%llu slot=%u view=%llx nextObserved=%s\n",
                             tick,i,view,kind);
            }
        }
    }
};
inline thread_local Views active{};
}
