// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#if defined(__linux__)

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <dirent.h>
#include <fstream>
#include <limits>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

#ifdef __ANDROID__
#include "../../../video_core/renderer_vulkan/gow3_affinity.h"
#endif
#include <time.h>
#include <unistd.h>

namespace Libraries::VideoOut::Gow3ThreadTrace {

struct ParsedTaskStat {
    std::string name;
    std::uint64_t cpu_ticks{};
    int processor{-1};
};

inline bool ParseTaskStat(std::string_view line, ParsedTaskStat& out) {
    const size_t open = line.find('(');
    const size_t close = line.rfind(')');
    if (open == std::string_view::npos || close == std::string_view::npos || close <= open ||
        close + 2 >= line.size()) {
        return false;
    }
    out.name.assign(line.substr(open + 1, close - open - 1));
    line.remove_prefix(close + 2);
    std::uint64_t user_ticks = 0;
    std::uint64_t system_ticks = 0;
    bool have_user = false;
    bool have_system = false;
    bool have_processor = false;
    size_t field = 0; // The first token after comm is proc stat field 3 (state).
    while (!line.empty()) {
        const size_t end = line.find(' ');
        const auto token = line.substr(0, end == std::string_view::npos ? line.size() : end);
        if (field == 11 || field == 12 || field == 36) {
            std::uint64_t value = 0;
            const auto [ptr, ec] = std::from_chars(token.data(), token.data() + token.size(), value);
            if (ec != std::errc{} || ptr != token.data() + token.size()) {
                return false;
            }
            if (field == 11) {
                user_ticks = value;
                have_user = true;
            } else if (field == 12) {
                system_ticks = value;
                have_system = true;
            } else if (value <= static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
                out.processor = static_cast<int>(value);
                have_processor = true;
            }
        }
        if (end == std::string_view::npos) {
            break;
        }
        line.remove_prefix(end + 1);
        ++field;
    }
    if (!have_user || !have_system || !have_processor) {
        return false;
    }
    out.cpu_ticks = user_ticks + system_ticks;
    return true;
}

class Sampler {
public:
    static Sampler& Instance() {
        static Sampler sampler;
        return sampler;
    }

    void Report() {
        if (!enabled) {
            return;
        }
        struct Row {
            int tid{};
            std::string name;
            double cpu_ms{};
            std::array<std::uint64_t, 64> core_hits{};
            std::uint64_t active_samples{};
        };
        std::vector<Row> rows;
        {
            std::scoped_lock lock{mutex};
            rows.reserve(tasks.size());
            for (auto& [tid, task] : tasks) {
                const auto ticks = task.window_ticks;
                if (ticks) {
                    Row row;
                    row.tid = tid;
                    row.name = task.name;
                    row.cpu_ms = double(ticks) * 1000.0 / double(ticks_per_second);
                    row.core_hits = task.window_core_hits;
                    row.active_samples = task.window_active_samples;
                    rows.push_back(std::move(row));
                }
                task.window_ticks = 0;
                task.window_core_hits.fill(0);
                task.window_active_samples = 0;
            }
        }
        const double sampler_ms = sampler_cpu_ns.exchange(0, std::memory_order_relaxed) / 1e6;
        const auto emit_core = [&](int core) {
            std::vector<const Row*> active;
            for (const auto& row : rows) {
                if (core < static_cast<int>(row.core_hits.size()) && row.core_hits[core]) {
                    active.push_back(&row);
                }
            }
            std::sort(active.begin(), active.end(), [core](const Row* a, const Row* b) {
                if (a->core_hits[core] != b->core_hits[core]) {
                    return a->core_hits[core] > b->core_hits[core];
                }
                return a->cpu_ms > b->cpu_ms;
            });
            std::printf(" core%d[", core);
            const size_t count = std::min<size_t>(6, active.size());
            for (size_t i = 0; i < count; ++i) {
                const auto& row = *active[i];
                std::printf("%s%d:%s cpu=%.1fms", i ? ";" : "", row.tid,
                            row.name.c_str(), row.cpu_ms);
                std::printf(" core%d_hits=%llu", core,
                            static_cast<unsigned long long>(row.core_hits[core]));
            }
            std::printf("]");
        };
        std::printf("GOW CPU thread trace: interval=250ms; per-thread CPU from proc ticks "
                    "(tick resolution); core attribution is last-processor sample counts, "
                    "not exact residency; sampler_cpu_ms=%.2f;",
                    sampler_ms);
        emit_core(6);
        emit_core(7);
        std::printf("\n");
    }

private:
    struct Task {
        std::string name;
        std::uint64_t previous_ticks{};
        bool primed{};
        std::uint64_t window_ticks{};
        std::array<std::uint64_t, 64> window_core_hits{};
        std::uint64_t window_active_samples{};
    };

    Sampler() {
        const char* trace = std::getenv("GOW3_THREAD_TRACE");
        enabled = trace && trace[0] == '1';
#ifdef __ANDROID__
        enabled = enabled || Gow3Affinity::SelectedProfile() != 0;
#endif
        ticks_per_second = static_cast<std::uint64_t>(std::max<long>(1, sysconf(_SC_CLK_TCK)));
        if (enabled) {
            std::printf("GOW CPU thread trace enabled: interval=250ms, /proc/self/task stat\n");
            worker = std::jthread([this](std::stop_token stop) { Loop(stop); });
        }
    }

    static std::uint64_t ThreadCpuNs() {
        timespec time{};
        if (clock_gettime(CLOCK_THREAD_CPUTIME_ID, &time) != 0) {
            return 0;
        }
        return std::uint64_t(time.tv_sec) * 1'000'000'000ull + std::uint64_t(time.tv_nsec);
    }

    void Loop(std::stop_token stop) {
        while (!stop.stop_requested()) {
            const auto start = ThreadCpuNs();
            SampleTasks();
            const auto end = ThreadCpuNs();
            if (end >= start) {
                sampler_cpu_ns.fetch_add(end - start, std::memory_order_relaxed);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(250));
        }
    }

    void SampleTasks() {
        DIR* directory = opendir("/proc/self/task");
        if (!directory) {
            return;
        }
        std::scoped_lock lock{mutex};
        while (const auto* item = readdir(directory)) {
            if (item->d_name[0] < '0' || item->d_name[0] > '9') {
                continue;
            }
            char* tail = nullptr;
            const long tid_value = std::strtol(item->d_name, &tail, 10);
            if (!tail || *tail || tid_value <= 0 || tid_value > std::numeric_limits<int>::max()) {
                continue;
            }
            const std::string path = std::string("/proc/self/task/") + item->d_name + "/stat";
            std::ifstream stream{path};
            std::string line;
            if (!std::getline(stream, line)) {
                continue;
            }
            ParsedTaskStat parsed;
            if (!ParseTaskStat(line, parsed)) {
                continue;
            }
            auto& task = tasks[static_cast<int>(tid_value)];
#ifdef __ANDROID__
            Gow3Affinity::Audit(static_cast<int>(tid_value), parsed.name.c_str(), parsed.processor,
                                task.primed && parsed.cpu_ticks > task.previous_ticks);
#endif
            task.name = std::move(parsed.name);
            if (task.primed && parsed.cpu_ticks >= task.previous_ticks) {
                const auto delta = parsed.cpu_ticks - task.previous_ticks;
                task.window_ticks += delta;
                if (delta) {
                    ++task.window_active_samples;
                    if (parsed.processor >= 0 &&
                        parsed.processor < static_cast<int>(task.window_core_hits.size())) {
                        ++task.window_core_hits[parsed.processor];
                    }
                }
            }
            task.previous_ticks = parsed.cpu_ticks;
            task.primed = true;
        }
        closedir(directory);
    }

    bool enabled{};
    std::uint64_t ticks_per_second{100};
    std::mutex mutex;
    std::unordered_map<int, Task> tasks;
    std::atomic<std::uint64_t> sampler_cpu_ns{0};
    std::jthread worker;
};

} // namespace Libraries::VideoOut::Gow3ThreadTrace

#endif // __linux__
