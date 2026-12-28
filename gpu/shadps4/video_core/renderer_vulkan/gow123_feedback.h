// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
// Configure Vulkan C and C++ headers together before the first Vulkan include.
#include "vk_common.h"

namespace Gow123 {
inline const char* Root() {
    static const char* root = std::getenv("GOW123_ROOT");
    return root;
}
inline bool Restore() {
    static const bool restore = Root() && std::getenv("GOW123_RESTORE");
    return restore;
}
inline std::atomic<bool> restored{}, live{};
inline std::atomic<unsigned> requests{}, hits{}, unknown{}, failed{};
inline std::atomic<unsigned long long> driver_ns{};
inline bool Mark(const char* file) {
    if (!Root()) return false;
    std::ofstream out(std::filesystem::path(Root()) / file);
    out << "1\n";
    out.close();
    return bool(out);
}

// Vulkan 1.3 feedback reports application-cache hits, not IR3 variant IDs.
// Only attach feedback to ordinary creation, never pipeline binary replay.
template<class Info, class Create>
auto CreatePipeline(const Info& info, const char* kind, Create create) {
    if (!Root()) return create(info);
    auto ci = info;
    VkPipelineCreationFeedback feedback{};
    VkPipelineCreationFeedbackCreateInfo chain{};
    chain.sType = VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO;
    chain.pNext = const_cast<void*>(ci.pNext);
    chain.pPipelineCreationFeedback = &feedback;
    ci.pNext = &chain;
    const auto start = std::chrono::steady_clock::now();
    auto result = create(ci);
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - start).count();
    const bool ok = static_cast<int>(result.result) == VK_SUCCESS;
    const bool valid = ok && (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT);
    const bool hit = valid && (feedback.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT);
    if (!ok) ++failed;
    else if (!valid) ++unknown;
    else if (hit) ++hits;
    driver_ns += ns;
    const unsigned count = ++requests;
    if (count == 1 || count % 128 == 0 || !ok || (live && (!hit || ns >= 1000000))) {
        std::fprintf(stderr,"GOW123 create phase=%s kind=%s valid=%d appHit=%d us=%lld total=%u hits=%u unknown=%u failed=%u\n",
            live ? "game" : Restore() ? "restore" : "offline", kind, int(valid), int(hit),
            static_cast<long long>(ns/1000), count, hits.load(), unknown.load(), failed.load());
    }
    return result;
}
inline void Warm(unsigned loaded, unsigned total) {
    if (!Root()) return;
    std::fprintf(stderr,"GOW123 warm phase=%s slot=%d keys=%u/%u created=%u appHits=%u unknown=%u failed=%u driverUs=%llu\n",
        Restore() ? "restore" : "offline", int(restored.load()),loaded,total,
        requests.load(), hits.load(), unknown.load(), failed.load(), driver_ns.load()/1000);
    if (Restore()) {
        const bool cold = requests.load() > 0 && !unknown.load() && !failed.load() && !hits.load();
        if (cold) std::fprintf(stderr,"GOW123 zero application cache hits, rollback next boot\n");
        if (!cold && restored && loaded && loaded == total) {
            std::error_code ec;
            std::filesystem::remove(std::filesystem::path(Root())/"booting",ec);
        } else {
            Mark("failed");
        }
        live = true;
    }
}
} // namespace Gow123
