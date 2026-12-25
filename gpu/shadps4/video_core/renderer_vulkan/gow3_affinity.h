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
#endif

namespace Gow3Affinity {

enum class Worker {
    GpuComm,
    DrawRec,
    VkRecorder,
};

struct CpuSet {
    std::array<int, 2> cpus;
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
        case Worker::GpuComm: return {{7, -1}, 1};
        case Worker::DrawRec: return {{6, -1}, 1};
        case Worker::VkRecorder: return {{5, -1}, 1};
        }
    }
    if (profile == 4) {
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
    return end && *end == '\0' && parsed >= 0 && parsed <= 4 ? static_cast<int>(parsed) : 0;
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

inline void Apply(Worker worker) {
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
                if (CPU_ISSET(cpu, &before)) CPU_SET(cpu, &candidate);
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
        } else if (sched_setaffinity(0, sizeof(candidate), &candidate) != 0) {
            set_errno = errno;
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
                 "GOW affinity profile=%d thread=%s requested=%s allowed=%s target=%s effective=%s cpu_now=%d status=%s errno=%d\n",
                 profile, WorkerName(worker), requested_text, before_text, candidate_text,
                 effective_text, sched_getcpu(), status, set_errno);
    std::fflush(stderr);
}
#endif

} // namespace Gow3Affinity
