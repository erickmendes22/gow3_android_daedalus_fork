// SPDX-FileCopyrightText: Copyright 2020 yuzu Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <limits>
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_semaphore.h"

#include "common/assert.h"

namespace Vulkan {

constexpr u64 WAIT_TIMEOUT = std::numeric_limits<u64>::max();

Semaphore::Semaphore(const Instance& instance_) : instance{instance_} {
    const vk::StructureChain semaphore_chain = {
        vk::SemaphoreCreateInfo{},
        vk::SemaphoreTypeCreateInfo{
            .semaphoreType = vk::SemaphoreType::eTimeline,
            .initialValue = 0,
        },
    };
    auto [semaphore_result, sem] =
        instance.GetDevice().createSemaphoreUnique(semaphore_chain.get());
    ASSERT_MSG(semaphore_result == vk::Result::eSuccess, "Failed to create master semaphore: {}",
               vk::to_string(semaphore_result));
    semaphore = std::move(sem);
}

Semaphore::~Semaphore() = default;

// Both a counter query and a successful timeline wait prove a lower
// bound. A racing publisher may already have observed a higher value.
static void Publish130(std::atomic<u64>& completed, u64 value) {
    u64 known = completed.load(std::memory_order_relaxed);
    while (known < value &&
           !completed.compare_exchange_weak(known, value, std::memory_order_release,
                                             std::memory_order_relaxed)) {}
}

void Semaphore::Refresh() {
    auto [result, counter] = instance.GetDevice().getSemaphoreCounterValue(*semaphore);
    if (result != vk::Result::eSuccess) {
        ASSERT_MSG(false, "Failed to get master semaphore value: {} completed={} next={}",
                   vk::to_string(result), KnownGpuTick(), CurrentTick());
        return;
    }
    Publish130(gpu_tick, counter);
}

void Semaphore::Wait(u64 tick) {
    // No need to wait if the GPU is ahead of the tick
    if (IsFree(tick)) {
        return;
    }
    // Update the GPU tick and try again
    Refresh();
    if (IsFree(tick)) {
        return;
    }

    // If none of the above is hit, fallback to a regular wait
    const vk::SemaphoreWaitInfo wait_info = {
        .semaphoreCount = 1,
        .pSemaphores = &semaphore.get(),
        .pValues = &tick,
    };

    for (;;) {
        const auto result = instance.GetDevice().waitSemaphores(&wait_info, WAIT_TIMEOUT);
        if (result == vk::Result::eSuccess) break;
        if (result == vk::Result::eTimeout) continue;
        // Device loss is terminal. Never spin or report unfinished work as retired.
        ASSERT_MSG(false, "Timeline wait failed: {} target={} completed={} next={}",
                   vk::to_string(result), tick, gpu_tick.load(), CurrentTick());
        return;
    }
    Publish130(gpu_tick, tick);
}

} // namespace Vulkan
