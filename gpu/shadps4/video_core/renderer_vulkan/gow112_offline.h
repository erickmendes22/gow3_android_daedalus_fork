// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

namespace Gow112 {
// Only the dedicated offline process may exit on a stalled driver.
// One heartbeat spans instance creation, cache loading, compilation and save.
inline std::atomic<unsigned> progress111{};
inline void Watch() {
    if (!std::getenv("GOW3_PRECOMPILE_ONLY")) return;
    static const bool started=[] {
        std::fprintf(stderr,"GOW112 offline initializing Vulkan\n");
        const char* cancel=std::getenv("GOW111_CANCEL");
        std::thread([cancel=std::string(cancel ? cancel : "")] {
            unsigned before=0, idle=0;
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                const auto done=progress111.load(std::memory_order_relaxed);
                idle=before==done ? idle+1 : 0;
                before=done;
                std::error_code ec;
                if (!cancel.empty() && std::filesystem::exists(cancel,ec) && !ec) std::_Exit(80);
                if (idle>=180) {
                    std::fprintf(stderr,"GOW112 offline stalled heartbeat=%u\n",done);
                    std::_Exit(79);
                }
            }
        }).detach();
        return true;
    }();
    (void)started;
}
}
