// SPDX-FileCopyrightText: Copyright 2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdlib>
#ifdef __ANDROID__
#include <cerrno>
#include <cstdio>
#include <sched.h>
#include <unistd.h>
#include <mutex>
#include <map>
#endif

namespace Gow3Affinity {

enum class Worker {
    GpuComm,
    DrawRec,
    VkRecorder,
};

struct CpuSet {
    std::array<int, 6> cpus;
    unsigned count;
};

// Profile 0 leaves R77's existing scheduling policy untouched. The other profiles
// isolate the three measured workers; profile 4 allows VkRecorder on either CPU 4 or 5.
inline constexpr CpuSet Requested(int profile, Worker worker) {
    if (profile == 1) {
        switch (worker) {
        case Worker::GpuComm: return {{6, -1}, 1};
        case Worker::DrawRec: return {{7, -1}, 1};
        case Worker::VkRecorder: return {{5, -1}, 1};
        }
    }
    if (profile == 2) {
        switch (worker) {
        case Worker::GpuComm: return {{6, -1}, 1};
        case Worker::DrawRec: return {{5, -1}, 1};
        case Worker::VkRecorder: return {{7, -1}, 1};
        }
    }
    if (profile == 3) {
        switch (worker) {
        case Worker::GpuComm: return {{6, -1}, 1};
        case Worker::DrawRec: return {{4, 5}, 2};
        case Worker::VkRecorder: return {{7, -1}, 1};
        }
    }
    // Keep the two submission workers isolated. The recorder can migrate
    // across the Android general pool when one of its CPUs is busy.
    if (profile == 5 && worker == Worker::VkRecorder) return {{0,1,2,3,4,5}, 6};
    if (profile == 4 || profile == 5) {
        switch (worker) {
        case Worker::GpuComm: return {{6, -1}, 1};
        case Worker::DrawRec: return {{7, -1}, 1};
        case Worker::VkRecorder: return {{4, 5}, 2};
        }
    }
    return {{-1, -1}, 0};
}

inline int SelectedProfile() {
    const char* value = std::getenv("GOW3_AFFINITY_PROFILE");
    if (!value || !*value) {
        return 0;
    }
    char* end = nullptr;
    const long parsed = std::strtol(value, &end, 10);
    return end && *end == '\0' && parsed >= 0 && parsed <= 5 ? static_cast<int>(parsed) : 0;
}

#ifdef __ANDROID__
inline const char* WorkerName(Worker worker) {
    switch (worker) {
    case Worker::GpuComm: return "GpuComm";
    case Worker::DrawRec: return "DrawRec";
    case Worker::VkRecorder: return "VkRecorder";
    }
    return "unknown";
}

inline void FormatCpus(const cpu_set_t& set, char* output, std::size_t capacity) {
    std::size_t used = 0;
    if (capacity == 0) return;
    output[0] = '\0';
    int n = std::snprintf(output, capacity, "{");
    if (n < 0) return;
    used = static_cast<std::size_t>(n) < capacity ? static_cast<std::size_t>(n) : capacity - 1;
    bool first = true;
    for (int cpu = 0; cpu < CPU_SETSIZE && used + 1 < capacity; ++cpu) {
        if (!CPU_ISSET(cpu, &set)) continue;
        n = std::snprintf(output + used, capacity - used, "%s%d", first ? "" : ",", cpu);
        if (n < 0) break;
        used += static_cast<std::size_t>(n) < capacity - used
                    ? static_cast<std::size_t>(n)
                    : capacity - used - 1;
        first = false;
    }
    if (used + 1 < capacity) {
        std::snprintf(output + used, capacity - used, "}");
    }
}

// A child can inherit a pinned renderer's mask. Track owners by native TID,
// including multiple recorders. Unregister before a TID can be recycled.
struct Owners {
    std::mutex mutex;
    std::map<int, Worker> workers;
};
inline Owners& Registry() {
    static auto* owners = new Owners;
    return *owners;
}
struct Registration {
    int tid = gettid();
    ~Registration() {
        auto& owners = Registry();
        std::lock_guard guard(owners.mutex);
        owners.workers.erase(tid);
    }
};
// Android may narrow a task cpuset at runtime. Try the preferred mask first
// because an inherited 0-5 affinity is not proof that 6 and 7 are disallowed.
inline int Pin(int tid, const cpu_set_t& target, const cpu_set_t& available, Worker worker) {
    if (sched_setaffinity(tid,sizeof(target),&target)==0) return 0;
    const int error=errno;
    if (error!=EINVAL || !std::getenv("GOW_MALI148")) return error;
    int high=-1, second=-1;
    for (int i=0;i<CPU_SETSIZE;++i) if (CPU_ISSET(i,&available)) {
        second=high;
        high=i;
    }
    if (high<0) return error;
    cpu_set_t fallback{};
    if (worker==Worker::VkRecorder) fallback=available;
    else {
        const int cpu=worker==Worker::GpuComm && second>=0 ? second : high;
        CPU_SET(cpu,&fallback);
    }
    return sched_setaffinity(tid,sizeof(fallback),&fallback)==0 ? 0 : errno;
}

inline void Audit(int tid, const char* name, int last, bool active) {
    static const int profile = SelectedProfile();
    if (!profile) return;
    auto& owners = Registry();
    std::lock_guard guard(owners.mutex);
    auto it = owners.workers.find(tid);
    const bool general = it == owners.workers.end();
    cpu_set_t current{}, target{};
    if (sched_getaffinity(tid, sizeof(current), &current)) {
        if (errno != ESRCH) std::fprintf(stderr,"GOW79 audit tid=%d readError=%d\n",tid,errno);
        return;
    }
    if (general) {
        for (int i=0; i<6; ++i) CPU_SET(i, &target);
    } else {
        auto request = Requested(profile, it->second);
        for (unsigned i=0; i<request.count; ++i) CPU_SET(request.cpus[i], &target);
    }
    bool violation = false;
    for (int i=0; i<CPU_SETSIZE; ++i) {
        if (CPU_ISSET(i,&current) && !CPU_ISSET(i,&target)) { violation=true; break; }
    }
    int error=0;
    if (violation) {
        if (!general) error=Pin(tid,target,current,it->second);
        else if (sched_setaffinity(tid,sizeof(target),&target)) error=errno;
    }
    if (violation || (active && last==6 && !CPU_ISSET(6,&target))) {
        cpu_set_t after{};
        const int readError = sched_getaffinity(tid,sizeof(after),&after) ? errno : 0;
        std::fprintf(stderr,"GOW79 audit tid=%d name=%s last=%d before6=%d before7=%d repair=%d errno=%d readError=%d after6=%d after7=%d\n",
            tid,name,last,!!CPU_ISSET(6,&current),!!CPU_ISSET(7,&current),int(violation),error,readError,!!CPU_ISSET(6,&after),!!CPU_ISSET(7,&after));
    }
}

inline void Apply(Worker worker) {
    if (SelectedProfile()) {
        thread_local Registration registration;
        auto& owners = Registry();
        std::lock_guard guard(owners.mutex);
        owners.workers[registration.tid] = worker;
    }
    const int profile = SelectedProfile();
    cpu_set_t before;
    CPU_ZERO(&before);
    if (sched_getaffinity(0, sizeof(before), &before) != 0) {
        std::fprintf(stderr, "GOW affinity profile=%d thread=%s status=getaffinity-failed errno=%d\n",
                     profile, WorkerName(worker), errno);
        std::fflush(stderr);
        return;
    }

    char requested_text[32] = "R77";
    char before_text[256] = "{}";
    char candidate_text[256] = "{}";
    char effective_text[256] = "{}";
    FormatCpus(before, before_text, sizeof(before_text));
    const CpuSet requested = Requested(profile, worker);
    cpu_set_t candidate;
    CPU_ZERO(&candidate);
    if (profile > 0) {
        std::size_t used = 0;
        int n = std::snprintf(requested_text, sizeof(requested_text), "{");
        used = n > 0 ? static_cast<std::size_t>(n) : 0;
        for (unsigned i = 0; i < requested.count; ++i) {
            const int cpu = requested.cpus[i];
            if (i != 0 && used < sizeof(requested_text)) {
                n = std::snprintf(requested_text + used, sizeof(requested_text) - used, ",");
                if (n > 0) used += static_cast<std::size_t>(n);
            }
            if (cpu >= 0 && cpu < CPU_SETSIZE) {
                CPU_SET(cpu, &candidate); // Inherited pool excludes 6 and 7. Kernel enforces cpuset.
                if (used < sizeof(requested_text)) {
                    n = std::snprintf(requested_text + used, sizeof(requested_text) - used, "%d", cpu);
                    if (n > 0) used += static_cast<std::size_t>(n);
                }
            }
        }
        if (used + 1 < sizeof(requested_text)) {
            std::snprintf(requested_text + used, sizeof(requested_text) - used, "}");
        }
        FormatCpus(candidate, candidate_text, sizeof(candidate_text));
    }

    const char* status = "R77-baseline";
    int set_errno = 0;
    if (profile > 0) {
        bool has_allowed_cpu = false;
        for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
            has_allowed_cpu = has_allowed_cpu || CPU_ISSET(cpu, &candidate);
        }
        if (!has_allowed_cpu) {
            status = "no-requested-cpu-allowed";
        } else if ((set_errno=Pin(0,candidate,before,worker)) != 0) {
            status = "setaffinity-failed";
        } else {
            status = "applied";
        }
    }
    cpu_set_t effective;
    CPU_ZERO(&effective);
    if (sched_getaffinity(0, sizeof(effective), &effective) == 0) {
        FormatCpus(effective, effective_text, sizeof(effective_text));
    }
    std::fprintf(stderr,
                 "GOW affinity profile=%d thread=%s requested=%s inherited=%s target=%s effective=%s cpu_now=%d status=%s errno=%d\n",
                 profile, WorkerName(worker), requested_text, before_text, candidate_text,
                 effective_text, sched_getcpu(), status, set_errno);
    std::fflush(stderr);
}
#else
inline void Apply(Worker) {}
#endif

} // namespace Gow3Affinity
