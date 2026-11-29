// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "gow3_toggles.h"
#include <ranges>
#include "common/assert.h"
#include "video_core/renderer_vulkan/liverpool_to_vk.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_runtime.h"
#include "video_core/renderer_vulkan/vk_mali_visual_trace.h"
#include "video_core/renderer_vulkan/vk_mali_perf_stats.h"
#include "video_core/renderer_vulkan/vk_scheduler.h"
#include "video_core/texture_cache/blit_helper.h"
#include "video_core/texture_cache/image.h"
#include "video_core/texture_cache/read_barrier_policy.h"
#include "video_core/texture_cache/retired_image_rebind_policy.h"

#include <vk_mem_alloc.h>
#include <algorithm>
#include <atomic>
#include <array>
#include <chrono>
#include <cstdio>
#include <mutex>
#include <vector>
#include <cstdlib>

namespace VideoCore {

using namespace Vulkan;

Common::IncrementalIdProvider<u64> Image::global_image_uid{};

static vk::ImageUsageFlags ImageUsageFlags(const Vulkan::Instance& instance,
                                           const ImageInfo& info) {
    vk::ImageUsageFlags usage = vk::ImageUsageFlagBits::eTransferSrc |
                                vk::ImageUsageFlagBits::eTransferDst |
                                vk::ImageUsageFlagBits::eSampled;
    if (!info.props.is_block) {
        if (info.props.is_depth) {
            usage |= vk::ImageUsageFlagBits::eDepthStencilAttachment;
        } else {
            usage |= vk::ImageUsageFlagBits::eColorAttachment;
            if (instance.IsAttachmentFeedbackLoopLayoutSupported()) {
                usage |= vk::ImageUsageFlagBits::eAttachmentFeedbackLoopEXT;
            }
            // panvk_image_can_use_afbc() refuses STORAGE usage. The generic
            // "always STORAGE" policy silently disables AFBC on every ordinary
            // Mali color render target, even when the guest never imageStores.
            // Keep the original policy on other GPUs, MSAA, 3D, BC images,
            // wider formats and when a writable shader image is requested.
            // TextureCache upgrades a pure RT to STORAGE on first imageStore,
            // preserving old pixels with its existing ExpandImage/CopyImage.
            // GOW3_MALI_AFBC_COLOR_RT=0 restores the original all-STORAGE path.
            const char* afbc = std::getenv("GOW3_MALI_AFBC_COLOR_RT");
            const bool afbc_color =
                std::getenv("GOW3_ANDROID_PORT") != nullptr &&
                instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
                (!afbc || afbc[0] != '0') &&
                !info.props.needs_storage && !info.props.is_block &&
                !info.props.is_volume && info.type == AmdGpu::ImageType::Color2D &&
                info.num_samples == 1 && info.num_bits <= 32;
            if (afbc_color) {
                Vulkan::MaliPerfStats::CountAfbcCandidate();
            } else if (info.num_samples == 1 || instance.IsMultisampleStorageImageSupported()) {
                usage |= vk::ImageUsageFlagBits::eStorage;
            }
        }
    } else {
        // Similarly to above, we specify storage usage. This is typically not supported by
        // compressed formats, but may be used for uncompressed views. In order to satisfy this,
        // we will also specify the extended usage bit.
        usage |= vk::ImageUsageFlagBits::eStorage;
    }

    return usage;
}

static vk::ImageType ConvertImageType(AmdGpu::ImageType type) noexcept {
    switch (type) {
    case AmdGpu::ImageType::Color1D:
    case AmdGpu::ImageType::Color1DArray:
        return vk::ImageType::e1D;
    case AmdGpu::ImageType::Color2D:
    case AmdGpu::ImageType::Color2DMsaa:
    case AmdGpu::ImageType::Color2DArray:
        return vk::ImageType::e2D;
    case AmdGpu::ImageType::Color3D:
        return vk::ImageType::e3D;
    default:
        UNREACHABLE();
    }
}

static vk::FormatFeatureFlags2 FormatFeatureFlags(const vk::ImageUsageFlags usage_flags,
                                                  bool needs_storage = false) {
    vk::FormatFeatureFlags2 feature_flags{};
    if (usage_flags & vk::ImageUsageFlagBits::eTransferSrc) {
        feature_flags |= vk::FormatFeatureFlagBits2::eTransferSrc;
    }
    if (usage_flags & vk::ImageUsageFlagBits::eTransferDst) {
        feature_flags |= vk::FormatFeatureFlagBits2::eTransferDst;
    }
    if (usage_flags & vk::ImageUsageFlagBits::eSampled) {
        feature_flags |= vk::FormatFeatureFlagBits2::eSampledImage;
    }
    if (usage_flags & vk::ImageUsageFlagBits::eColorAttachment) {
        feature_flags |= vk::FormatFeatureFlagBits2::eColorAttachment;
    }
    if (usage_flags & vk::ImageUsageFlagBits::eDepthStencilAttachment) {
        feature_flags |= vk::FormatFeatureFlagBits2::eDepthStencilAttachment;
    }
    // When the guest genuinely performs imageStore, require a format that
    // supports storage images. Only speculative STORAGE is excluded from this
    // check: it can be dropped on devices that reject this optional usage.
    if (needs_storage && (usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        feature_flags |= vk::FormatFeatureFlagBits2::eStorageImage;
    }
    return feature_flags;
}

// Two separate GPU-image pools, NEVER a BC3<->RGBA32 format alias. Every reuse
// requires the identical VkImageCreateInfo and the same VMA allocator.
// Scheduler::DeferOperation destroys retired Image objects only after the
// Vulkan submission has completed, so returned images cannot be in flight.
// Reusing the VkImage saves PanVK BC emulation shadow/image setup and VMA work.
namespace {
struct RetiredBcImage {
    VkImage image{};
    VmaAllocation allocation{};
    VmaAllocator allocator{};
    VkImageCreateInfo create{};
    VkDeviceSize bytes{};
    // VMA allocation is unchanged from pool retirement to reuse. Cache the
    // expensive allocation-info lookup once, instead of for every candidate
    // in each PanVK cold-image miss.
    VmaAllocationInfo2 memory_info{};
    bool prewarmed{};
};
// Cached VkImage memory requirements are valid only for one Vulkan device
// lifetime. Instance destruction bumps the generation, so a reused handle
// cannot inherit the old device's requirements.
std::atomic<uint64_t> rebind_requirements_generation{1};
struct BcPool {
    std::mutex mutex;
    std::vector<RetiredBcImage> images;
    VkDeviceSize bytes = 0;
    uint64_t hits = 0, misses = 0, stored = 0, discarded = 0;
    uint64_t miss_empty = 0, miss_incompatible = 0;
    uint64_t trim_limit = 0, purge_budget = 0, reject_budget = 0;
    uint64_t trim_duplicate = 0;
    uint64_t etc2_hits = 0, etc2_misses = 0, etc2_stored = 0;
    uint64_t rebind_out = 0; // withdrawals for VMA rebind, not trim or purge
    uint64_t rebind_shape_reserved = 0; // exact images protected from rebind
    uint64_t prewarm_hits = 0, prewarm_stored = 0, prewarm_evicted = 0;
    uint64_t same_extent_key_misses = 0;
};
BcPool& GetBcPool() {
    // Deliberately never destroyed by static teardown. Instance::~Instance()
    // calls FlushMaliBcImagePool before its VMA allocator is destroyed.
    static auto* const pool = new BcPool{};
    return *pool;
}
BcPool& GetRgba128Pool() {
    static auto* const pool = new BcPool{};
    return *pool;
}
BcPool& GetTransientPool() {
    static auto* const pool = new BcPool{};
    return *pool;
}
constexpr VkDeviceSize BcPoolLimit = 128ULL * 1024 * 1024;
constexpr VkDeviceSize BcPoolEntryLimit = 64ULL * 1024 * 1024;
constexpr size_t BcPoolMaxEntries = 24;
// The 200 R32G32B32A32Uint creations/641 ms on G720 justify recycling
// identically described, GPU-retired images. Separate quota means no BCn
// eviction regression; 64 MiB maximum guards against OOM on unified memory.
constexpr VkDeviceSize Rgba128PoolLimit = 64ULL * 1024 * 1024;
constexpr VkDeviceSize Rgba128PoolEntryLimit = 32ULL * 1024 * 1024;
constexpr size_t Rgba128PoolMaxEntries = 24;
// These formats caused slow native PanVK allocations in the G720 logs.
// Keep them separate from ETC2/BC and RGBA128, with a strict RAM ceiling.
constexpr VkDeviceSize TransientPoolLimit = 96ULL * 1024 * 1024;
constexpr VkDeviceSize TransientPoolEntryLimit = 16ULL * 1024 * 1024;
constexpr size_t TransientPoolMaxEntries = 32;
// The November 8 ETC2 log reports 15 MiB CURRENT retained occupancy, NOT a
// 15 MiB cap: 67 exact-image hits, 445 misses and zero limit/budget evictions.
// We allow up to 256 MiB for retired BC/ETC2 images during scene transitions,
// while preserving a separate 96 MiB RGBA128 ceiling and the mandatory live
// device-memory budget guard (reject at 90%, reclaim incompatible at 82%).
// This higher ceiling is headroom for other scenes, NOT an explanation or
// guaranteed cure for the logged cold/shape-incompatible allocation misses.
constexpr VkDeviceSize BcScenePoolLimit = 256ULL * 1024 * 1024;
constexpr VkDeviceSize Rgba128ScenePoolLimit = 96ULL * 1024 * 1024;
constexpr size_t ScenePoolMaxEntries = 64;
bool ScenePoolRetentionEnabled() {
    static const bool enabled = [] {
        const char* value = std::getenv("GOW3_MALI_SCENE_IMAGE_RETENTION");
        return value && value[0] == '1';
    }();
    return enabled;
}
bool IsRgba128Image(const VkImageCreateInfo& ci) {
    return ci.format == VK_FORMAT_R32G32B32A32_UINT;
}
bool IsTransientImage(const VkImageCreateInfo& ci) {
    return ci.format == VK_FORMAT_R8_UNORM ||
           ci.format == VK_FORMAT_R8G8B8A8_UINT ||
           ci.format == VK_FORMAT_R8G8B8A8_SRGB;
}
bool IsEtc2Image(const VkImageCreateInfo& ci) {
    return ci.format == VK_FORMAT_ETC2_R8G8B8A8_UNORM_BLOCK ||
           ci.format == VK_FORMAT_ETC2_R8G8B8A8_SRGB_BLOCK;
}
BcPool& ImagePoolFor(const VkImageCreateInfo& ci) {
    if (IsRgba128Image(ci)) return GetRgba128Pool();
    if (IsTransientImage(ci)) return GetTransientPool();
    return GetBcPool();
}
VkDeviceSize PoolLimit(const VkImageCreateInfo& ci) {
    const char* low = std::getenv("GOW3_ANDROID_8GB_MEMORY");
    if (low && low[0] == '1') {
        if (IsTransientImage(ci)) return 32ULL * 1024 * 1024;
        return IsRgba128Image(ci) ? 32ULL * 1024 * 1024 : 64ULL * 1024 * 1024;
    }
    if (IsTransientImage(ci)) return TransientPoolLimit;
    if (ScenePoolRetentionEnabled()) {
        return IsRgba128Image(ci) ? Rgba128ScenePoolLimit : BcScenePoolLimit;
    }
    return IsRgba128Image(ci) ? Rgba128PoolLimit : BcPoolLimit;
}
size_t PoolMaxEntries(const VkImageCreateInfo& ci) {
    if (IsTransientImage(ci)) return TransientPoolMaxEntries;
    if (ScenePoolRetentionEnabled()) return ScenePoolMaxEntries;
    return IsRgba128Image(ci) ? Rgba128PoolMaxEntries : BcPoolMaxEntries;
}
void ReportImagePool(const BcPool& pool, bool rgba128) {
    const bool transient = &pool == &GetTransientPool();
    std::printf("GOW3_%s_IMAGE_POOL hits=%llu misses=%llu stored=%llu drop=%llu retained_mib=%llu\n",
                transient ? "TRANSIENT" : rgba128 ? "RGBA128" : "BC",
                (unsigned long long)pool.hits, (unsigned long long)pool.misses,
                (unsigned long long)pool.stored, (unsigned long long)pool.discarded,
                (unsigned long long)(pool.bytes >> 20));
    std::printf("GOW3_%s_IMAGE_POOL_DIAG miss_empty=%llu miss_incompatible=%llu "
                "trim_limit=%llu purge_budget=%llu reject_budget=%llu duplicate_evict=%llu entries=%zu\n",
                transient ? "TRANSIENT" : rgba128 ? "RGBA128" : "BC",
                (unsigned long long)pool.miss_empty,
                (unsigned long long)pool.miss_incompatible,
                (unsigned long long)pool.trim_limit,
                (unsigned long long)pool.purge_budget,
                (unsigned long long)pool.reject_budget,
                (unsigned long long)pool.trim_duplicate, pool.images.size());
    if (pool.rebind_out || pool.rebind_shape_reserved)
        std::printf("GOW3_%s_IMAGE_POOL_REBIND_OUT count=%llu unique_shape_preserved=%llu\n",
                    transient ? "TRANSIENT" : rgba128 ? "RGBA128" : "BC",
                    (unsigned long long)pool.rebind_out,
                    (unsigned long long)pool.rebind_shape_reserved);
    // 'retained_mib' is CURRENT free-list occupancy, not its quota. Report
    // ETC2 separately so a low value is not confused with a 15 MiB limit.
    if (!rgba128 && !transient) {
        VkDeviceSize etc2_bytes = 0;
        size_t etc2_entries = 0;
        for (const auto& entry : pool.images) {
            if (!IsEtc2Image(entry.create)) continue;
            etc2_bytes += entry.bytes;
            ++etc2_entries;
        }
        std::printf("GOW3_ETC2_IMAGE_POOL hits=%llu misses=%llu stored=%llu "
                    "retained_mib=%llu entries=%zu limit_mib=%llu "
                    "bc_total_retained_mib=%llu\n",
                    (unsigned long long)pool.etc2_hits,
                    (unsigned long long)pool.etc2_misses,
                    (unsigned long long)pool.etc2_stored,
                    (unsigned long long)(etc2_bytes >> 20), etc2_entries,
                    (unsigned long long)(BcScenePoolLimit >> 20),
                    (unsigned long long)(pool.bytes >> 20));
    }
}

bool SameBcCreate(const VkImageCreateInfo& a, const VkImageCreateInfo& b) {
    return !a.pNext && !b.pNext &&
        a.flags == b.flags && a.imageType == b.imageType &&
        a.format == b.format && a.extent.width == b.extent.width &&
        a.extent.height == b.extent.height && a.extent.depth == b.extent.depth &&
        a.mipLevels == b.mipLevels && a.arrayLayers == b.arrayLayers &&
        a.samples == b.samples && a.tiling == b.tiling && a.usage == b.usage &&
        a.sharingMode == b.sharingMode && a.queueFamilyIndexCount == 0 &&
        b.queueFamilyIndexCount == 0 && a.initialLayout == b.initialLayout;
}

bool BcPoolHasBudget(VmaAllocator allocator) {
    // Do not hold a recyclable pool when the shared RAM heap is near exhaustion.
    const VkPhysicalDeviceMemoryProperties* props{};
    vmaGetMemoryProperties(allocator, &props);
    if (!props) return false;
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator, budgets.data());
    bool found_local = false;
    for (uint32_t i = 0; i < props->memoryHeapCount; ++i) {
        if (!(props->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT)) continue;
        if (!budgets[i].budget) continue;
        found_local = true;
        // When free headroom is <10% of the live budget, destroy freed
        // images rather than allowing this pool to retain additional RAM.
        const char* low = std::getenv("GOW3_ANDROID_8GB_MEMORY");
        const uint64_t reserve_pct = low && low[0] == '1' ? 20 : 10;
        if (budgets[i].usage > budgets[i].budget / 100 * (100 - reserve_pct)) return false;
    }
    return found_local;
}
void DestroyBcEntry(RetiredBcImage& e) {
    if (e.image) vmaDestroyImage(e.allocator, e.image, e.allocation);
    e.image = VK_NULL_HANDLE;
}
void TrimBcPool(BcPool& pool, VkDeviceSize need, const VkImageCreateInfo& ci) {
    while (!pool.images.empty() &&
           (pool.bytes + need > PoolLimit(ci) || pool.images.size() >= PoolMaxEntries(ci))) {
        // In scene changes an FIFO pool can evict the only retained copy of
        // one image shape while keeping copies of another. Retain duplicates
        // while there is space, but preferentially reclaim any surplus exact
        // duplicate before a unique shape when the pool reaches its cap.
        // No format reinterpretation, GPU lifetime or budget change.
        size_t victim = 0;
        bool surplus_duplicate = false;
        for (size_t i = 0; i < pool.images.size(); ++i) {
            unsigned newer_copies = 0;
            const auto& candidate = pool.images[i];
            for (size_t j = i + 1; j < pool.images.size(); ++j) {
                if (candidate.allocator == pool.images[j].allocator &&
                    SameBcCreate(candidate.create, pool.images[j].create)) {
                    if (++newer_copies >= 1) break;
                }
            }
            // Prefer preserving at least one of every distinct shape.
            // This cannot enlarge the pool or change Vulkan compatibility.
            if (newer_copies >= 1) {
                victim = i;
                surplus_duplicate = true;
                break;
            }
        }
        if (!surplus_duplicate && &pool == &GetRgba128Pool()) {
            const auto hot = [](const RetiredBcImage& e) {
                const auto& x = e.create.extent;
                return x.width == 4096 && (x.height == 168 || x.height == 184 ||
                    x.height == 208 || x.height == 232 || x.height == 248);
            };
            if (hot(pool.images[victim])) {
                for (size_t i = 0; i < pool.images.size(); ++i) {
                    if (!hot(pool.images[i])) { victim = i; break; }
                }
            }
        }
        auto e = pool.images[victim];
        pool.images.erase(pool.images.begin() + victim);
        pool.bytes -= e.bytes;
        ++pool.discarded;
        ++pool.trim_limit;
        if (surplus_duplicate) ++pool.trim_duplicate;
        if (e.prewarmed) ++pool.prewarm_evicted;
        DestroyBcEntry(e);
    }
}
// If live Vulkan allocations approach the shared heap budget, previously
// retired *incompatible* images still occupy VMA blocks while a fresh image
// has to be created. Reclaim a bounded amount of this idle memory BEFORE
// vmaCreateImage, rather than waiting for an eventual 90%-budget return guard.
// Never touch live images, merge BC/RGBA formats or change GPU completion.
void ReclaimIdleImagesBeforeAllocate(VmaAllocator allocator,
                                     const VkImageCreateInfo& requested) {
    if (!ScenePoolRetentionEnabled()) return;
    // The reference PanVK memory-budget path caches its system-memory
    // availability query for 100 ms. Do not add an independent budget
    // ioctl on each of the hundreds of unmatched VkImage allocations in a
    // GoW3 transition. VMA's WITHIN_BUDGET guard still applies to every
    // allocation; only this optional retired-image reclamation is sampled.
    static thread_local std::chrono::steady_clock::time_point next_budget_check{};
    const auto now = std::chrono::steady_clock::now();
    if (now < next_budget_check) return;
    next_budget_check = now + std::chrono::milliseconds(100);
    const VkPhysicalDeviceMemoryProperties* properties{};
    vmaGetMemoryProperties(allocator, &properties);
    if (!properties) return;
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(allocator, budgets.data());
    uint64_t used = 0, budget = 0;
    for (uint32_t i = 0; i < properties->memoryHeapCount; ++i) {
        if (!(properties->memoryHeaps[i].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) ||
            !budgets[i].budget)
            continue;
        if (budgets[i].usage * 100 >= budgets[i].budget * 82) {
            used = std::max<uint64_t>(used, budgets[i].usage);
            budget = std::max<uint64_t>(budget, budgets[i].budget);
        }
    }
    if (!budget || used * 100 < budget * 82) return;
    // Destroy at most 64 MiB of retired images per cold miss. A background
    // pool hit always takes precedence, and no image still in use is touched.
    auto& bc = GetBcPool();
    auto& rgba = GetRgba128Pool();
    auto& transient = GetTransientPool();
    std::scoped_lock lock{bc.mutex, rgba.mutex, transient.mutex};
    VkDeviceSize reclaimed = 0;
    uint32_t retired = 0;
    constexpr VkDeviceSize max_reclaim = 64ULL * 1024 * 1024;
    for (auto* pool : {&transient, &rgba, &bc}) {
        for (size_t i = 0; i < pool->images.size() && reclaimed < max_reclaim;) {
            auto& candidate = pool->images[i];
            if (candidate.allocator != allocator ||
                SameBcCreate(candidate.create, requested)) {
                ++i;
                continue;
            }
            auto old = candidate;
            pool->images.erase(pool->images.begin() + i);
            pool->bytes -= old.bytes;
            ++pool->discarded;
            ++pool->purge_budget;
            if (old.prewarmed) ++pool->prewarm_evicted;
            reclaimed += old.bytes;
            ++retired;
            DestroyBcEntry(old);
        }
        if (reclaimed >= max_reclaim) break;
    }
    if (retired) {
        std::printf("GOW3_MALI_IMAGE_PREALLOC_RECLAIM images=%u retired_mib=%llu "
                    "heap_mib=%llu budget_mib=%llu incoming_format=%d\n",
                    retired, (unsigned long long)(reclaimed >> 20),
                    (unsigned long long)(used >> 20),
                    (unsigned long long)(budget >> 20), int(requested.format));
    }
}

bool TakeBcImage(VmaAllocator allocator, const vk::ImageCreateInfo& ci,
                 VkImage& image, VmaAllocation& allocation, VkDeviceSize& bytes) {
    const auto raw = static_cast<VkImageCreateInfo>(ci);
    auto& pool = ImagePoolFor(raw);
    std::lock_guard lock{pool.mutex};
    const auto it = std::find_if(pool.images.rbegin(), pool.images.rend(),
        [&](const RetiredBcImage& e) {
            return e.allocator == allocator && SameBcCreate(e.create, raw);
        });
    if (it == pool.images.rend()) {
        ++pool.misses;
        if (IsEtc2Image(raw)) ++pool.etc2_misses;
        if (pool.images.empty()) ++pool.miss_empty;
        else ++pool.miss_incompatible;
        // Equal allocation bytes are not a Vulkan compatibility key. Report
        // exact extent/format near misses with the actual differing fields.
        const auto near = std::find_if(pool.images.begin(), pool.images.end(), [&](const RetiredBcImage& e) {
            const auto& a = e.create;
            return a.format == raw.format && a.extent.width == raw.extent.width &&
                a.extent.height == raw.extent.height && a.extent.depth == raw.extent.depth;
        });
        if (near != pool.images.end()) {
            const auto n = ++pool.same_extent_key_misses;
            if (n <= 8 || (n & 127u) == 0)
                std::printf("GOW3_MALI_POOL_KEY_MISS count=%llu format=%d extent=%ux%u same_allocator=%d flags=%x/%x usage=%x/%x mips=%u/%u layers=%u/%u samples=%u/%u type=%u/%u tiling=%u/%u\n",
                    (unsigned long long)n, int(raw.format), raw.extent.width, raw.extent.height,
                    int(near->allocator == allocator), unsigned(near->create.flags), unsigned(raw.flags),
                    unsigned(near->create.usage), unsigned(raw.usage), near->create.mipLevels, raw.mipLevels,
                    near->create.arrayLayers, raw.arrayLayers, unsigned(near->create.samples), unsigned(raw.samples),
                    unsigned(near->create.imageType), unsigned(raw.imageType), unsigned(near->create.tiling), unsigned(raw.tiling));
        }
        if ((pool.misses + pool.hits) % (IsRgba128Image(raw) ? 64 : 128) == 0)
            ReportImagePool(pool, IsRgba128Image(raw));
        return false;
    }
    auto e = *it;
    pool.images.erase(std::next(it).base());
    pool.bytes -= e.bytes;
    image = e.image;
    allocation = e.allocation;
    bytes = e.bytes;
    ++pool.hits;
    if (e.prewarmed) {
        ++pool.prewarm_hits;
        std::printf("GOW3_MALI_PREWARM_LOOKUP_HIT format=%d extent=%ux%u mips=%u hits=%llu stored=%llu trimmed=%llu\n",
            int(raw.format), raw.extent.width, raw.extent.height, raw.mipLevels,
            (unsigned long long)pool.prewarm_hits, (unsigned long long)pool.prewarm_stored,
            (unsigned long long)pool.prewarm_evicted);
    }
    if (IsEtc2Image(raw)) ++pool.etc2_hits;
    if ((pool.misses + pool.hits) % (IsRgba128Image(raw) ? 64 : 128) == 0)
        ReportImagePool(pool, IsRgba128Image(raw));
    return true;
}
// An EXACT image-pool miss need not mean a fresh device-memory allocation.
// BCn and RGBA128 have different Vulkan image descriptions, and MUST NEVER
// share a live VkImage/view or its previous pixels. They may, however, use
// the same completed, NON-DEDICATED VMA suballocation in succession when the
// new Vulkan memory requirements explicitly allow it.
//
// We destroy the old retired image first, create/bind a NEW VkImage and let
// the normal texture-upload and layout code initialize the new contents.
// The fallback is the original vmaCreateImage on any incompatibility/failure.
// Only GOW3_MALI_REBIND_RETIRED_MEMORY=1 permits this experiment on Mali.
bool RebindRetiredImageMemory(vk::Device device, VmaAllocator allocator,
                              const vk::ImageCreateInfo& requested_ci, VkImage& image,
                              VmaAllocation& allocation, VkDeviceSize& bytes) {
    static const bool enabled = [] {
        const char* option = std::getenv("GOW3_MALI_REBIND_RETIRED_MEMORY");
        return option && option[0] == '1';
    }();
    const VkImageCreateInfo requested = static_cast<VkImageCreateInfo>(requested_ci);
    if (!enabled || requested.pNext || requested.queueFamilyIndexCount ||
        requested.sharingMode != VK_SHARING_MODE_EXCLUSIVE ||
        (requested.flags & (VK_IMAGE_CREATE_SPARSE_BINDING_BIT |
                            VK_IMAGE_CREATE_DISJOINT_BIT |
                            VK_IMAGE_CREATE_PROTECTED_BIT)))
        return false;

    // This cost was previously invisible to image_vk_allocate: on failed
    // compatibility searches vkCreateImage/getImageMemoryRequirements2 is
    // performed here, destroyed, then the caller creates another VkImage.
    // Only Mali's existing lightweight perf heartbeat records the duration.
    const MaliPerfStats::Scoped rebind_probe{
        MaliPerfStats::Stage::ImageRebindProbe, MaliPerfStats::Enabled()};

    // A failed rebind can otherwise issue vkCreateImage + destroyImage here,
    // then repeat vkCreateImage during the caller's normal VMA allocation.
    // Memory requirements are stable for identical no-pNext image creation
    // parameters on the same VkDevice. Keep a bounded *per-thread* memo,
    // invalidated when the renderer/allocator is destroyed. Always re-check
    // the current retired pool: new GPU-completed images may be eligible.
    struct RebindRequirements {
        VkDevice device;
        VkImageCreateInfo description;
        VkMemoryRequirements requirements;
        bool dedicated;
    };
    static thread_local std::vector<RebindRequirements> requirements_cache;
    static thread_local uint64_t seen_generation = 0;
    const auto generation = rebind_requirements_generation.load(std::memory_order_acquire);
    if (seen_generation != generation) {
        requirements_cache.clear();
        seen_generation = generation;
    }
    const auto device_handle = static_cast<VkDevice>(device);
    const auto cached = std::find_if(
        requirements_cache.begin(), requirements_cache.end(),
        [&](const RebindRequirements& old) {
            return old.device == device_handle && SameBcCreate(old.description, requested);
        });

    auto& bc = GetBcPool();
    auto& rgba = GetRgba128Pool();
    auto& transient = GetTransientPool();
    // G720: 125 transient images were consumed for VMA rebind in one scene.
    // Preserve the final exact image of each R8/RGBA8 shape, like ETC2.
    // Set GOW3_MALI_TRANSIENT_REBIND_LAST=1 for the previous behavior.
    static const bool protect_transient = [] {
        const char* opt = std::getenv("GOW3_MALI_TRANSIENT_REBIND_LAST");
        return !opt || opt[0] != '1';
    }();
    const auto reserved_shape = [&](const BcPool& pool, const RetiredBcImage& candidate) {
        const bool etc2 = IsEtc2Image(candidate.create);
        const bool transient_image = protect_transient && IsTransientImage(candidate.create);
        static const bool protect_hot_shapes = [] {
            const char* opt = std::getenv("GOW3_MALI_PROTECT_HOT_IMAGE_SHAPES");
            return !opt || opt[0] != '0';
        }();
        const bool hot_shape = protect_hot_shapes && (&pool == &bc || &pool == &rgba);
        if (!etc2 && !transient_image && !hot_shape) return false;
        size_t identical = 0;
        for (const auto& other : pool.images) {
            if (other.allocator == allocator &&
                SameBcCreate(other.create, candidate.create)) ++identical;
        }
        return etc2 ? ProtectLastRetiredEtc2(identical)
                    : ProtectLastRetiredTransient(identical);
    };
    {
        std::scoped_lock lock{bc.mutex, rgba.mutex, transient.mutex};
        // Do not issue a driver vkCreateImage just to reject a *known*
        // incompatible allocation. A missing cache entry preserves the old
        // compatibility query; a cache hit checks every CURRENT pool entry.
        bool has_candidate = false;
        for (const auto* pool : {&transient, &rgba, &bc}) {
            for (const auto& entry : pool->images) {
                if (entry.allocator != allocator || reserved_shape(*pool, entry))
                    continue;
                if (cached != requirements_cache.end()) {
                    const auto& req = cached->requirements;
                    const auto& info = entry.memory_info;
                    const bool etc2_target = IsEtc2Image(requested);
                    if (!CanRebindRetiredImageMemory(
                            req.size, req.alignment, req.memoryTypeBits, cached->dedicated,
                            info.allocationInfo.size, info.allocationInfo.offset,
                            info.allocationInfo.memoryType, info.dedicatedMemory,
                            etc2_target && pool == &bc))
                        continue;
                }
                has_candidate = true;
                break;
            }
            if (has_candidate) break;
        }
        if (!has_candidate) {
            if (cached != requirements_cache.end())
                MaliPerfStats::CountImageRebindFastReject();
            return false;
        }
    }
    MaliPerfStats::CountImageRebindCandidate();
    const auto create_result = device.createImage(requested_ci);
    if (create_result.result != vk::Result::eSuccess) return false;
    const vk::Image new_image = create_result.value;
    const VkImage new_handle = static_cast<VkImage>(new_image);
    vk::MemoryDedicatedRequirements dedicated{};
    vk::MemoryRequirements2 requirements2{.pNext = &dedicated};
    const vk::ImageMemoryRequirementsInfo2 request_info{.image = new_image};
    device.getImageMemoryRequirements2(&request_info, &requirements2);
    const auto& requirements = requirements2.memoryRequirements;
    if (cached == requirements_cache.end()) {
        if (requirements_cache.size() >= 64)
            requirements_cache.erase(requirements_cache.begin());
        auto plain_description = requested;
        plain_description.pNext = nullptr;
        plain_description.pQueueFamilyIndices = nullptr;
        requirements_cache.push_back(
            {device_handle, plain_description, requirements,
             dedicated.requiresDedicatedAllocation == VK_TRUE});
    }
    if (dedicated.requiresDedicatedAllocation || requirements.size == 0) {
        device.destroyImage(new_image);
        return false;
    }

    // ETC2 can consume a modest surplus from already-retired VMA blocks,
    // but never evict or reinterpret an in-flight Vulkan image.
    const bool etc2_target = IsEtc2Image(requested);
    RetiredBcImage retired{};
    {
        std::scoped_lock lock{bc.mutex, rgba.mutex, transient.mutex};
        BcPool* best_pool = nullptr;
        size_t best_index = 0;
        VkDeviceSize best_bytes = ~VkDeviceSize{0};
        for (auto* pool : {&transient, &rgba, &bc}) {
            for (size_t i = 0; i < pool->images.size(); ++i) {
                const auto& candidate = pool->images[i];
                if (candidate.allocator != allocator ||
                    candidate.bytes < requirements.size ||
                    candidate.bytes >= best_bytes)
                    continue;
                if (reserved_shape(*pool, candidate)) {
                    ++pool->rebind_shape_reserved;
                    continue;
                }
                const auto& info = candidate.memory_info;
                if (!CanRebindRetiredImageMemory(
                        requirements.size, requirements.alignment,
                        requirements.memoryTypeBits,
                        dedicated.requiresDedicatedAllocation,
                        info.allocationInfo.size, info.allocationInfo.offset,
                        info.allocationInfo.memoryType, info.dedicatedMemory,
                        etc2_target && pool == &bc))
                    continue;
                best_pool = pool;
                best_index = i;
                best_bytes = candidate.bytes;
            }
        }
        if (best_pool) {
            retired = best_pool->images[best_index];
            best_pool->images.erase(best_pool->images.begin() + best_index);
            best_pool->bytes -= retired.bytes;
            ++best_pool->rebind_out;
            if (retired.prewarmed) ++best_pool->prewarm_evicted;
        }
    }
    if (!retired.image) {
        // We already made a driver VkImage, and the normal allocation below
        // will create a second one. Count this wasted probe explicitly.
        MaliPerfStats::CountImageRebindIncompatible();
        device.destroyImage(new_image);
        return false;
    }

    // NEVER bind overlapping retired and new image objects. The old image
    // has already completed on the GPU before entry to its recycling pool.
    device.destroyImage(vk::Image{retired.image});
    const VkResult bind_result = vmaBindImageMemory(allocator, retired.allocation, new_handle);
    if (bind_result != VK_SUCCESS) {
        device.destroyImage(new_image);
        vmaFreeMemory(allocator, retired.allocation);
        // Fallback below will create a fully independent image/allocation.
        std::printf("GOW3_MALI_IMAGE_REBIND rejected=%d; falling back to VMA\n",
                    int(bind_result));
        return false;
    }
    image = new_handle;
    allocation = retired.allocation;
    bytes = retired.bytes;
    MaliPerfStats::CountImageRebindSuccess();
    static std::atomic<uint64_t> rebind_hits{0};
    const auto hits = rebind_hits.fetch_add(1, std::memory_order_relaxed) + 1;
    if (hits <= 4 || (hits & 63u) == 0) {
        std::printf("GOW3_MALI_IMAGE_REBIND hits=%llu old_format=%d new_format=%d "
                    "bytes=%llu requested=%llu\n",
                    (unsigned long long)hits, int(retired.create.format),
                    int(requested.format), (unsigned long long)bytes,
                    (unsigned long long)requirements.size);
    }
    return true;
}

bool ReturnBcImage(VmaAllocator allocator, const vk::ImageCreateInfo& ci,
                   VkImage image, VmaAllocation allocation, VkDeviceSize bytes, bool prewarmed = false) {
    auto raw = static_cast<VkImageCreateInfo>(ci);
    const auto max_entry = IsTransientImage(raw) ? TransientPoolEntryLimit :
                           IsRgba128Image(raw) ? Rgba128PoolEntryLimit : BcPoolEntryLimit;
    if (!bytes || bytes > max_entry) return false;
    if (raw.pNext || raw.queueFamilyIndexCount) return false;
    auto& pool = ImagePoolFor(raw);
    std::lock_guard lock{pool.mutex};
    if (!BcPoolHasBudget(allocator)) {
        // Image cache memory must never compete with live textures at high
        // pressure; release all previously pooled entries on this allocator.
        ++pool.reject_budget;
        for (size_t i = pool.images.size(); i-- > 0;) {
            if (pool.images[i].allocator != allocator) continue;
            auto e = pool.images[i];
            pool.images.erase(pool.images.begin() + i);
            pool.bytes -= e.bytes;
            ++pool.discarded;
            ++pool.purge_budget;
            if (e.prewarmed) ++pool.prewarm_evicted;
            DestroyBcEntry(e);
        }
        return false;
    }
    TrimBcPool(pool, bytes, raw);
    if (pool.bytes + bytes > PoolLimit(raw)) return false;
    raw.pNext = nullptr;
    raw.pQueueFamilyIndices = nullptr;
    VmaAllocationInfo2 memory_info{};
    // An exact-image pool hit does not need this info, but storing it once
    // makes the cross-description rebind candidate scan O(n) cheap comparisons
    // instead of O(n) VMA allocation-info API calls under both pool locks.
    static const bool rebind_enabled = [] {
        const char* option = std::getenv("GOW3_MALI_REBIND_RETIRED_MEMORY");
        return option && option[0] == '1';
    }();
    if (rebind_enabled)
        vmaGetAllocationInfo2(allocator, allocation, &memory_info);
    pool.images.push_back({image, allocation, allocator, raw, bytes, memory_info, prewarmed});
    if (prewarmed) ++pool.prewarm_stored;
    pool.bytes += bytes;
    ++pool.stored;
    if (IsEtc2Image(raw)) ++pool.etc2_stored;
    return true;
}

struct CachedImageFormatProbe {
    vk::Result result{vk::Result::eErrorFormatNotSupported};
    vk::SampleCountFlags samples{vk::SampleCountFlagBits::e1};
};
// A Vulkan image-format answer is immutable for one physical device and
// format/type/tiling/usage/flags signature. PanVK may reject optional storage
// and extended usage for BCn. Cache both supported and explicitly unsupported
// signatures to avoid redundant driver calls at every scene transition.
// Only Mali uses this optimization; Turnip, pNext queries and other errors
// preserve the original query path. Thread-local avoids extra hot-path locks.
CachedImageFormatProbe ProbeImageFormat(const Vulkan::Instance& instance,
                                       const vk::PhysicalDeviceImageFormatInfo2& info) {
    const auto query = [&]() {
        const Vulkan::MaliPerfStats::Scoped timer{
            Vulkan::MaliPerfStats::Stage::ImageFormatQuery, Vulkan::MaliPerfStats::Enabled()};
        const auto answer = instance.GetPhysicalDevice().getImageFormatProperties2(info);
        CachedImageFormatProbe result{};
        result.result = answer.result;
        if (answer.result == vk::Result::eSuccess)
            result.samples = answer.value.imageFormatProperties.sampleCounts;
        return result;
    };
    const char* toggle = std::getenv("GOW3_MALI_IMAGE_FORMAT_QUERY_CACHE");
    if (!std::getenv("GOW3_ANDROID_PORT") ||
        instance.GetPhysicalDevice().getProperties().vendorID != 0x13B5 ||
        (toggle && toggle[0] == '0') || info.pNext)
        return query();
    struct Entry {
        VkPhysicalDevice device{};
        vk::Format format{};
        vk::ImageType type{};
        vk::ImageTiling tiling{};
        vk::ImageUsageFlags usage{};
        vk::ImageCreateFlags flags{};
        CachedImageFormatProbe probe{};
    };
    static thread_local std::vector<Entry> entries;
    const auto device = static_cast<VkPhysicalDevice>(instance.GetPhysicalDevice());
    for (const auto& entry : entries) {
        if (entry.device == device && entry.format == info.format &&
            entry.type == info.type && entry.tiling == info.tiling &&
            entry.usage == info.usage && entry.flags == info.flags)
            return entry.probe;
    }
    const auto answer = query();
    if (answer.result == vk::Result::eSuccess ||
        answer.result == vk::Result::eErrorFormatNotSupported) {
        if (entries.size() >= 256) entries.erase(entries.begin());
        entries.push_back({device, info.format, info.type, info.tiling,
                           info.usage, info.flags, answer});
    }
    return answer;
}
} // namespace

void FlushMaliBcImagePool(VmaAllocator allocator) {
    rebind_requirements_generation.fetch_add(1, std::memory_order_acq_rel);
    // Both pools are retired before VMA allocator teardown; each pool owns
    // completely independent image handles, quotas and hit/miss counters.
    for (auto* target : {&GetBcPool(), &GetRgba128Pool(), &GetTransientPool()}) {
        auto& pool = *target;
        std::lock_guard lock{pool.mutex};
        for (size_t i = pool.images.size(); i-- > 0;) {
            if (pool.images[i].allocator != allocator) continue;
            auto e = pool.images[i];
            pool.images.erase(pool.images.begin() + i);
            pool.bytes -= e.bytes;
            DestroyBcEntry(e);
        }
    }
    auto& pool = GetBcPool();
    std::printf("GOW3_BC_IMAGE_POOL final_hits=%llu misses=%llu stored=%llu drop=%llu\n",
        (unsigned long long)pool.hits, (unsigned long long)pool.misses,
        (unsigned long long)pool.stored, (unsigned long long)pool.discarded);
    auto& rgba = GetRgba128Pool();
    std::printf("GOW3_RGBA128_IMAGE_POOL final_hits=%llu misses=%llu stored=%llu drop=%llu\n",
        (unsigned long long)rgba.hits, (unsigned long long)rgba.misses,
        (unsigned long long)rgba.stored, (unsigned long long)rgba.discarded);
    auto& transient = GetTransientPool();
    std::printf("GOW3_TRANSIENT_IMAGE_POOL final_hits=%llu misses=%llu stored=%llu drop=%llu rebind_out=%llu\n",
        (unsigned long long)transient.hits, (unsigned long long)transient.misses,
        (unsigned long long)transient.stored, (unsigned long long)transient.discarded,
        (unsigned long long)transient.rebind_out);
}

UniqueImage::~UniqueImage() {
    Destroy();
}

void PrewarmMaliImagePool(VmaAllocator allocator, bool feedback_loop_supported) {
    // Both descriptions come from the recorded *actual* cold allocations on
    // Poco X7 Pro G720: ETC2 2048x2048 mip11 (56.16 ms) and RGBA128
    // 4096x248 mip1 (51.45 ms). This runs on the startup thread, before
    // in-game rendering; all resources are immediately returned to the same
    // budget-guarded, exact-VkImageCreateInfo pool as ordinary retired images.
    // Never prewarm on non-Mali; the caller enforces the GPU vendor check.
    const char* opt = std::getenv("GOW3_MALI_VMA_PREWARM");
    if (opt && opt[0] == '0') return;

    constexpr auto local_usage = vk::ImageUsageFlagBits::eTransferSrc |
                                 vk::ImageUsageFlagBits::eTransferDst |
                                 vk::ImageUsageFlagBits::eSampled;
    vk::ImageCreateInfo etc2{
        .flags = {},
        .imageType = vk::ImageType::e2D,
        .format = vk::Format::eEtc2R8G8B8A8UnormBlock,
        .extent = {2048, 2048, 1},
        .mipLevels = 11,
        .arrayLayers = 1,
        .samples = vk::SampleCountFlagBits::e1,
        .tiling = vk::ImageTiling::eOptimal,
        .usage = local_usage,
        .sharingMode = vk::SharingMode::eExclusive,
        .initialLayout = vk::ImageLayout::eUndefined,
    };
    vk::ImageCreateInfo rgba = etc2;
    rgba.flags = vk::ImageCreateFlagBits::eMutableFormat |
                 vk::ImageCreateFlagBits::eExtendedUsage;
    rgba.format = vk::Format::eR32G32B32A32Uint;
    rgba.extent = {4096, 248, 1};
    rgba.mipLevels = 1;
    rgba.usage = local_usage | vk::ImageUsageFlagBits::eColorAttachment |
                 vk::ImageUsageFlagBits::eStorage;
    if (feedback_loop_supported)
        rgba.usage |= vk::ImageUsageFlagBits::eAttachmentFeedbackLoopEXT;

    const VmaAllocationCreateInfo allocation_ci{
        .flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
    };
    const bool bc_enabled = [] {
        const char* v = std::getenv("GOW3_MALI_BC_IMAGE_POOL");
        const char* e = std::getenv("GOW3_MALI_BCN_TO_ETC2");
        return (!v || v[0] != '0') && (!e || e[0] != '0');
    }();
    const bool rgba_enabled = [] {
        const char* v = std::getenv("GOW3_MALI_RGBA128_IMAGE_POOL");
        return !v || v[0] != '0';
    }();
    // The 2026-11-26 G720 log identifies 4096x208 RGBA128 as a 191.24ms
    // allocation. Keep the previous 248 shape and add the measured hot shape.
    auto rgba208 = rgba;
    rgba208.extent.height = 208;
    auto rgba232 = rgba;
    rgba232.extent.height = 232;
    // Cold allocations measured in the newest G720 trace. Keep exact
    // format/usage/extent keys, retain only within the original budgets.
    auto etc2_1024 = etc2;
    etc2_1024.extent = vk::Extent3D{1024, 2048, 1};
    etc2_1024.mipLevels = 10;
    // R14 G615: 1024x1024 mip10 cold allocation took 37.78 ms.
    auto etc2_square1024 = etc2;
    etc2_square1024.extent = vk::Extent3D{1024, 1024, 1};
    etc2_square1024.mipLevels = 10;
    auto etc2_256 = etc2;
    etc2_256.extent = vk::Extent3D{1024, 256, 1};
    etc2_256.mipLevels = 8;
    auto etc2_512 = etc2;
    etc2_512.extent = vk::Extent3D{512, 512, 1};
    etc2_512.mipLevels = 9;
    auto etc2_512x1024 = etc2_512;
    etc2_512x1024.extent.height = 1024;
    // Identical byte counts can describe different Vulkan shapes. R23's
    // 332.69 ms allocation was 1024x512, not the warmed 512x1024.
    auto etc2_1024x512 = etc2_512;
    etc2_1024x512.extent.width = 1024;
    // This request missed a retained image with one more mip level on G615.
    auto etc2_2048x1024 = etc2_1024;
    etc2_2048x1024.extent = vk::Extent3D{2048, 1024, 1};
    // Latest log: a first ETC2 128x128 mip7 allocation took 423.71 ms.
    auto etc2_128 = etc2;
    etc2_128.extent = vk::Extent3D{128, 128, 1};
    etc2_128.mipLevels = 7;
    auto rgba168 = rgba;
    rgba168.extent.height = 168;
    auto rgba184 = rgba;
    rgba184.extent.height = 184;
    // The G720 R14 trace also has repeated 2048-square ETC2 cold
    // allocations. Retain an extra exact shape within existing pool limits.
    for (const auto& ci : {etc2, etc2_1024, etc2_square1024, etc2_256, etc2_512, etc2_512x1024,
                           etc2_1024x512, etc2_2048x1024, etc2_128, etc2,
                           rgba208, rgba, rgba232, rgba168, rgba184, rgba208}) {
        if ((ci.format == etc2.format && !bc_enabled) ||
            (ci.format == rgba.format && !rgba_enabled)) continue;
        // Never allocate extra memory once VMA's shared heap is pressured.
        if (!BcPoolHasBudget(allocator)) break;
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = VK_NULL_HANDLE;
        VmaAllocationInfo info{};
        const auto start = std::chrono::steady_clock::now();
        const VkImageCreateInfo raw = static_cast<VkImageCreateInfo>(ci);
        const VkResult result = vmaCreateImage(allocator, &raw, &allocation_ci,
                                               &image, &allocation, &info);
        const auto ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - start).count();
        if (result != VK_SUCCESS) {
            // Optional prewarming must never make a supported game fail boot.
            std::printf("GOW3_MALI_VMA_PREWARM format=%d status=skipped result=%d\n",
                        int(ci.format), int(result));
            continue;
        }
        const bool retained = ReturnBcImage(allocator, ci, image, allocation, info.size, true);
        if (!retained) vmaDestroyImage(allocator, image, allocation);
        std::printf("GOW3_MALI_VMA_PREWARM format=%d retained=%d bytes=%llu ms=%.2f\n",
                    int(ci.format), int(retained),
                    (unsigned long long)info.size, ms);
    }
}

void UniqueImage::Destroy() {
    if (image) {
        const VkImage raw = static_cast<VkImage>(image);
        if (!recycle_bc || !ReturnBcImage(allocator, image_ci, raw, allocation, size_bytes))
            vmaDestroyImage(allocator, raw, allocation);
        image = vk::Image{};
        allocation = VK_NULL_HANDLE;
        size_bytes = 0;
        recycle_bc = false;
        reused_from_pool = false;
    }
}

void UniqueImage::Create(const vk::ImageCreateInfo& image_ci) {
    this->image_ci = image_ci;
    ASSERT(!image);
    const VmaAllocationCreateInfo alloc_ci = {
        .flags = VMA_ALLOCATION_CREATE_WITHIN_BUDGET_BIT,
        .usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE,
        .requiredFlags = 0,
        .preferredFlags = 0,
        .pool = VK_NULL_HANDLE,
        .pUserData = nullptr,
    };

    const VkImageCreateInfo image_ci_unsafe = static_cast<VkImageCreateInfo>(image_ci);
    VkImage unsafe_image{};
    if (recycle_bc && TakeBcImage(allocator, image_ci, unsafe_image, allocation, size_bytes)) {
        image = vk::Image{unsafe_image};
        reused_from_pool = true;
        return;
    }
    // After a safe exact-image miss, try reclaiming the MEMORY of a completed
    // incompatible retired image. It is re-bound to a fresh VkImage with
    // checked size/alignment/type; never recycle the old VkImage or its pixels.
    // This is opt-in and cannot affect the established Mali or Adreno paths.
    if (recycle_bc && RebindRetiredImageMemory(device, allocator, image_ci,
                                               unsafe_image, allocation, size_bytes)) {
        image = vk::Image{unsafe_image};
        reused_from_pool = true;
        return;
    }
    reused_from_pool = false;
    // The RGBA128 exact-image pool is disabled by default on G720 because
    // only 12 of 320 requests reused an identical Vulkan image. That MUST
    // NOT disable budget reclamation for the *new* RGBA128 allocations:
    // during the 780ms spike the BC pool held up to 163 MiB of completed,
    // incompatible images that could be freed before a new RGBA backing.
    // Earlier code accidentally gated the reclaim on recycle_bc, so the
    // reclaim never ran for RGBA128 with its pool disabled.
    const bool mali_rgba_cold_allocation =
        image_ci_unsafe.format == VK_FORMAT_R32G32B32A32_UINT &&
        ScenePoolRetentionEnabled() &&
        std::getenv("GOW3_MALI_CPU_PRESENT") != nullptr;
    if (recycle_bc || mali_rgba_cold_allocation) {
        ReclaimIdleImagesBeforeAllocate(allocator, image_ci_unsafe);
    }
    VmaAllocationInfo alloc_info{};
    VkResult result{};
    const auto allocation_started = std::chrono::steady_clock::now();
    {
        const Vulkan::MaliPerfStats::Scoped vk_image_alloc{
            Vulkan::MaliPerfStats::Stage::ImageVkAllocate, Vulkan::MaliPerfStats::Enabled()};
        result = vmaCreateImage(allocator, &image_ci_unsafe, &alloc_ci, &unsafe_image,
                                &allocation, &alloc_info);
    }
    // A budget rejection may be caused by already retired image memory.
    // On Mali only, drain that idle pool and retry once; never retry DeviceLost,
    // wait for live GPU work or relax WITHIN_BUDGET.
    const char* mali_cpu = std::getenv("GOW3_MALI_CPU_PRESENT");
    if (result == VK_ERROR_OUT_OF_DEVICE_MEMORY && mali_cpu && mali_cpu[0] == '1') {
        FlushMaliBcImagePool(allocator);
        result = vmaCreateImage(allocator, &image_ci_unsafe, &alloc_ci, &unsafe_image,
                                &allocation, &alloc_info);
        std::printf("GOW3_MALI_IMAGE_OOM_RETRY result=%d\n", int(result));
    }
    // A single PanVK allocation took 780 ms in the G720 capture. Record the
    // actual image dimensions/bytes on abnormal allocations: pool hit/miss
    // counters alone cannot distinguish driver stalls from oversized images.
    const auto allocation_ms = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - allocation_started).count();
    // The G615 log exposed a 78.64 ms cold Vulkan allocation outside both
    // recyclable categories. Measure slow creations of ANY image format when
    // the existing Mali perf sampler is enabled, without changing pool policy.
    if ((recycle_bc || mali_rgba_cold_allocation ||
         Vulkan::MaliPerfStats::Enabled()) && allocation_ms >= 25.0) {
        std::printf("GOW3_MALI_SLOW_IMAGE_ALLOC ms=%.2f format=%d vk_format=%s "
                    "extent=%ux%ux%u mips=%u layers=%u bytes=%llu result=%d\n",
                    allocation_ms, int(image_ci_unsafe.format),
                    vk::to_string(image_ci.format).c_str(),
                    image_ci_unsafe.extent.width, image_ci_unsafe.extent.height,
                    image_ci_unsafe.extent.depth, image_ci_unsafe.mipLevels,
                    image_ci_unsafe.arrayLayers,
                    (unsigned long long)alloc_info.size, int(result));
    }
    ASSERT_MSG(result == VK_SUCCESS, "Failed allocating image with error {}",
               vk::to_string(vk::Result{result}));
    image = vk::Image{unsafe_image};
    size_bytes = alloc_info.size;
}

Image::Image(const Vulkan::Instance& instance, Vulkan::Runtime& runtime_,
             Common::SlotVector<ImageView>& slot_image_views_, const ImageInfo& info_)
    : guest_begin{info_.guest_address}, guest_end{info_.guest_address + info_.guest_size},
      info{info_}, runtime{&runtime_}, slot_image_views{&slot_image_views_} {
    Gow3Stats::Timer timer{Gow3Stats::t_image_create};
    // Per-image immutable flag: the RAR barrier policy never changes while a
    // Vulkan image is live. This is scoped to PanVK; =0 reproduces old behavior.
    const char* rar_toggle = std::getenv("GOW3_MALI_IMAGE_RAR_ELIDE");
    mali_read_only_elision = std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
        (!rar_toggle || rar_toggle[0] != '0');
    if (info.pixel_format == vk::Format::eUndefined) {
        return;
    }

    const Vulkan::MaliPerfStats::Scoped mali_image_build{
        info.props.is_block ? Vulkan::MaliPerfStats::Stage::NewBcImage
        : info.pixel_format == vk::Format::eR32G32B32A32Uint
              ? Vulkan::MaliPerfStats::Stage::NewRgba128Image
              : Vulkan::MaliPerfStats::Stage::NewOtherImage,
        Vulkan::MaliPerfStats::Enabled()};
    image_uid = global_image_uid.Next();
    mip_hashes.resize(info.resources.levels);
    vk::ImageCreateFlags flags{vk::ImageCreateFlagBits::eMutableFormat |
                               vk::ImageCreateFlagBits::eExtendedUsage};
    if (info.props.is_volume) {
        flags |= vk::ImageCreateFlagBits::e2DArrayCompatible;
        if (instance.Is2dViewOf3dSupported()) {
            flags |= vk::ImageCreateFlagBits::e2DViewCompatibleEXT;
        }
    }
    if (info.props.is_block && instance.IsBlockTexelViewSupported()) {
        flags |= vk::ImageCreateFlagBits::eBlockTexelViewCompatible;
    }

    usage_flags = ImageUsageFlags(instance, info);
    format_features = FormatFeatureFlags(usage_flags, info.props.needs_storage);
    if (info.props.is_depth) {
        aspect_mask = vk::ImageAspectFlagBits::eDepth;
        if (info.props.has_stencil) {
            aspect_mask |= vk::ImageAspectFlagBits::eStencil;
        }
    }

    constexpr auto tiling = vk::ImageTiling::eOptimal;
    auto supported_format = instance.GetSupportedFormat(info.pixel_format, format_features);
    vk::PhysicalDeviceImageFormatInfo2 format_info{
        .format = supported_format,
        .type = ConvertImageType(info.type),
        .tiling = tiling,
        .usage = usage_flags,
        .flags = flags,
    };
    // Mali G720 does not expose A2B10G10R10_SNORM (format 9). A SINT or
    // UNORM packed reinterpretation corrupts negative values and hardware
    // texture filtering. Use RGBA16_SNORM as the physical image so shaders,
    // filtering, blending and color attachment writes retain signed-normalized
    // semantics. Upload/download are transposed on GPU by SnormTranscodeState;
    // no host-side per-texel conversion or extra CPU readback is introduced.
    // Do not change aliases, MSAA, volumes or external surface formats.
    const char* packed_opt = std::getenv("GOW3_MALI_SNORM10_FALLBACK");
    const bool mali_packed = std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
        (!packed_opt || packed_opt[0] != '0') &&
        info.pixel_format == vk::Format::eA2B10G10R10SnormPack32 &&
        !info.props.is_depth && !info.props.is_block &&
        !info.props.is_volume && info.type == AmdGpu::ImageType::Color2D &&
        info.resources.layers == 1 && info.num_samples == 1;
    // First try the REAL packed Vulkan image with optional STORAGE removed.
    // Never double the pixels to 64-bit when the 32-bit native image can work
    // after the same speculative-storage cleanup already used for other formats.
    bool native_packed_ok = !mali_packed;
    if (mali_packed) {
        native_packed_ok =
            instance.IsFormatSupported(info.pixel_format, format_features) &&
            ProbeImageFormat(instance, format_info).result == vk::Result::eSuccess;
        if (!native_packed_ok && !info.props.needs_storage &&
            (format_info.usage & vk::ImageUsageFlagBits::eStorage)) {
            auto native_without_storage = format_info;
            native_without_storage.usage &= ~vk::ImageUsageFlagBits::eStorage;
            native_packed_ok =
                instance.IsFormatSupported(info.pixel_format,
                    FormatFeatureFlags(native_without_storage.usage, false)) &&
                ProbeImageFormat(instance, native_without_storage).result ==
                    vk::Result::eSuccess;
        }
    }
    if (mali_packed && !native_packed_ok) {
        const auto alternative = vk::Format::eR16G16B16A16Snorm;
        auto alternate_info = format_info;
        alternate_info.format = alternative;
        alternate_info.flags = {};
        auto alternate_features = format_features;
        const auto supported = [&] {
            return instance.IsFormatSupported(alternative, alternate_features) &&
                   ProbeImageFormat(instance, alternate_info).result == vk::Result::eSuccess;
        };
        bool usable = supported();
        // The PS4 guest sometimes specifies STORAGE speculatively for an
        // image never used by imageStore. Match the existing PanVK optional-
        // storage fallback, but never drop STORAGE when the shader requires it.
        if (!usable && !info.props.needs_storage &&
            (alternate_info.usage & vk::ImageUsageFlagBits::eStorage)) {
            alternate_info.usage &= ~vk::ImageUsageFlagBits::eStorage;
            alternate_features = FormatFeatureFlags(alternate_info.usage, false);
            usable = supported();
        }
        if (usable) {
            supported_format = alternative;
            format_info = alternate_info;
            usage_flags = alternate_info.usage;
            format_features = alternate_features;
            flags = {};
            transcoded_snorm2101010 = true;
            static std::atomic<u32> selected{0};
            if (selected.fetch_add(1, std::memory_order_relaxed) < 4)
                std::printf("GOW3_MALI_SNORM10_FALLBACK guest=%s host=%s %ux%u mips=%u\n",
                            vk::to_string(info.pixel_format).c_str(),
                            vk::to_string(alternative).c_str(),
                            info.size.width, info.size.height, info.resources.levels);
        }
    }

    // Mali-only *host* BC1/BC3 -> ETC2 transcode. The guest image format,
    // guest_size, tiling and mip metadata remain BCn; only the physical image
    // format changes. Never use this for storage/attachment, 3D or MSAA.
    // Automatic PanVK path, not an end-user switch. ETC2 requires the
    // native format/usage capability query below; unsupported drivers always
    // keep their original BC backing. Only a developer env override can
    // disable this path for regression isolation.
    const char* etc2_opt = std::getenv("GOW3_MALI_BCN_TO_ETC2");
    const bool want_etc2 = std::getenv("GOW3_ANDROID_PORT") &&
                           instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
                           (!etc2_opt || etc2_opt[0] != '0') &&
                           info.props.is_block && !info.props.is_volume &&
                           !info.props.needs_storage &&
                           info.type == AmdGpu::ImageType::Color2D &&
                           info.resources.layers == 1 && info.num_samples == 1;
    const bool bc1 = info.pixel_format == vk::Format::eBc1RgbaUnormBlock ||
                     info.pixel_format == vk::Format::eBc1RgbaSrgbBlock;
    const bool bc3 = info.pixel_format == vk::Format::eBc3UnormBlock ||
                     info.pixel_format == vk::Format::eBc3SrgbBlock;
    if (want_etc2 && (bc1 || bc3)) {
        const bool srgb = info.pixel_format == vk::Format::eBc1RgbaSrgbBlock ||
                          info.pixel_format == vk::Format::eBc3SrgbBlock;
        const vk::Format target = srgb ? vk::Format::eEtc2R8G8B8A8SrgbBlock
                                       : vk::Format::eEtc2R8G8B8A8UnormBlock;
        constexpr auto required = vk::FormatFeatureFlagBits2::eSampledImage |
                                  vk::FormatFeatureFlagBits2::eTransferSrc |
                                  vk::FormatFeatureFlagBits2::eTransferDst;
        const auto target_usage = vk::ImageUsageFlagBits::eSampled |
                                  vk::ImageUsageFlagBits::eTransferDst |
                                  vk::ImageUsageFlagBits::eTransferSrc;
        // ETC2 storage images do not exist. BCn's speculative storage and
        // Mutable/ExtendedUsage flags cannot be carried to the ETC2 backing.
        auto etc2_info = format_info;
        etc2_info.format = target;
        etc2_info.usage = target_usage;
        etc2_info.flags = {};
        if (instance.IsFormatSupported(target, required) &&
            ProbeImageFormat(instance, etc2_info).result == vk::Result::eSuccess) {
            format_info = etc2_info;
            supported_format = target;
            usage_flags = target_usage;
            format_features = FormatFeatureFlags(usage_flags, info.props.needs_storage);
            flags = {};
            transcoded_bc_to_etc2 = true;
            static std::atomic<u32> selected{0};
            if (selected.fetch_add(1, std::memory_order_relaxed) < 12)
                std::printf("GOW3_MALI_BCN_TO_ETC2 guest=%s host=%s %ux%u mips=%u\n",
                            vk::to_string(info.pixel_format).c_str(),
                            vk::to_string(target).c_str(), info.size.width,
                            info.size.height, info.resources.levels);
        }
    }

    auto image_format_properties =
        ProbeImageFormat(instance, format_info);
    // The generic STORAGE bit is optional only for images the guest never writes.
    // For an actual shader imageStore (needs_storage), dropping STORAGE here
    // creates an invalid image view/descriptor and can hide the true PanVK
    // format-compatibility failure. Preserve required usage and report it.
    if (image_format_properties.result == vk::Result::eErrorFormatNotSupported &&
        !info.props.needs_storage &&
        (usage_flags & vk::ImageUsageFlagBits::eStorage)) {
        format_info.usage = usage_flags & ~vk::ImageUsageFlagBits::eStorage;
        image_format_properties = ProbeImageFormat(instance, format_info);
        if (image_format_properties.result == vk::Result::eSuccess) {
            usage_flags = format_info.usage;
            format_features = FormatFeatureFlags(usage_flags, info.props.needs_storage);
        } else {
            format_info.usage = usage_flags;
        }
    }
    // The PanVK BCn decoder can sample compressed blocks even when optional
    // ExtendedUsage is unavailable for the combination of image flags and
    // transfer usage. Keep BC data compressed and let the driver decode it:
    // silently reinterpreting BCn as RGBA8 would corrupt pitches and mipmaps.
    // Scope this retry strictly to Arm; Adreno retains the prior flags.
    if (image_format_properties.result == vk::Result::eErrorFormatNotSupported &&
        info.props.is_block &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
        (format_info.flags & vk::ImageCreateFlagBits::eExtendedUsage)) {
        const auto original_flags = format_info.flags;
        format_info.flags &= ~vk::ImageCreateFlagBits::eExtendedUsage;
        const auto retry = ProbeImageFormat(instance, format_info);
        if (retry.result == vk::Result::eSuccess) {
            flags = format_info.flags;
            image_format_properties = retry;
            LOG_WARNING(Render_Vulkan,
                        "PanVK BCn image compatibility: format {} accepted without "
                        "optional ExtendedUsage (usage {}, flags {})",
                        vk::to_string(supported_format), vk::to_string(usage_flags),
                        vk::to_string(flags));
        } else {
            format_info.flags = original_flags;
        }
    }
    if (image_format_properties.result == vk::Result::eErrorFormatNotSupported) {
        if (Vulkan::MaliVisualTrace::Enabled(instance.GetPhysicalDevice().getProperties().vendorID)) {
            const auto n = Vulkan::MaliVisualTrace::Add(Vulkan::MaliVisualTrace::Counts::unsupported_images);
            if (Vulkan::MaliVisualTrace::Sample(n))
                std::printf("GOW3_MALI_VISUAL event=image_unsupported seq=%llu uid=%llu guest=%#llx guest_format=%s physical=%s usage=%s\n",
                            (unsigned long long)n, (unsigned long long)image_uid,
                            (unsigned long long)info.guest_address,
                            vk::to_string(info.pixel_format).c_str(),
                            vk::to_string(supported_format).c_str(),
                            vk::to_string(format_info.usage).c_str());
        }
        LOG_ERROR(Render_Vulkan, "image format {} type {} is not supported (flags {}, usage {})",
                  vk::to_string(supported_format), vk::to_string(format_info.type),
                  vk::to_string(format_info.flags), vk::to_string(format_info.usage));
    }
    supported_samples = image_format_properties.result == vk::Result::eSuccess
                            ? image_format_properties.samples
                            : vk::SampleCountFlagBits::e1;

    const vk::ImageCreateInfo image_ci = {
        .flags = flags,
        .imageType = ConvertImageType(info.type),
        .format = supported_format,
        .extent{
            .width = info.size.width,
            .height = info.size.height,
            .depth = info.size.depth,
        },
        .mipLevels = static_cast<u32>(info.resources.levels),
        .arrayLayers = static_cast<u32>(info.resources.layers),
        .samples = LiverpoolToVK::NumSamples(info.num_samples, supported_samples),
        .tiling = tiling,
        .usage = usage_flags,
        .initialLayout = vk::ImageLayout::eUndefined,
    };

    backing = &backing_images.emplace_back();
    backing->num_samples = info.num_samples;
    backing->image = UniqueImage{instance.GetDevice(), instance.GetAllocator()};
    // Recycle ONLY completed images with an identical VkImageCreateInfo.
    // Two independent bounded pools: compressed BCn and the R32G32B32A32Uint
    // image used by the PS4 guest's opposite-format layout. Not cross-format
    // aliases: the existing guard and GPU-modified data rules stay unchanged.
    static const bool bc_pool_enabled = [] {
        const char* option = std::getenv("GOW3_MALI_BC_IMAGE_POOL");
        return !option || option[0] != '0';
    }();
    static const bool rgba128_pool_enabled = [] {
        const char* option = std::getenv("GOW3_MALI_RGBA128_IMAGE_POOL");
        return !option || option[0] != '0';
    }();
    static const bool transient_pool_enabled = [] {
        const char* option = std::getenv("GOW3_MALI_TRANSIENT_IMAGE_POOL");
        return !option || option[0] != '0';
    }();
    const bool is_mali = instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5 &&
                         std::getenv("GOW3_ANDROID_PORT") != nullptr;
    const bool transient_color = transient_pool_enabled && ScenePoolRetentionEnabled() &&
        info.type == AmdGpu::ImageType::Color2D && !info.props.is_depth &&
        info.num_samples == 1 && info.resources.layers == 1 &&
        info.resources.levels == 1 &&
        IsTransientImage(static_cast<VkImageCreateInfo>(image_ci));
    backing->image.recycle_bc = is_mali &&
        ((bc_pool_enabled && info.props.is_block) ||
         (rgba128_pool_enabled && image_ci.format == vk::Format::eR32G32B32A32Uint) ||
         transient_color);
    // Only the *actual* construction of these uncommon guest formats matters.
    // CollectImageFormatInfo probes every possible PS4 format on startup and
    // cannot prove the game requested it or that it cost any frame time.
    // Emit at most four events per format for a real guest image, without a
    // readback, texture conversion, global trace or per-frame instrumentation.
    if (is_mali &&
        (info.pixel_format == vk::Format::eA2B10G10R10SnormPack32 ||
         info.pixel_format == vk::Format::eD16UnormS8Uint)) {
        static std::atomic<u32> snorm_runtime_uses{0}, d16s8_runtime_uses{0};
        auto& count = info.pixel_format == vk::Format::eA2B10G10R10SnormPack32
                          ? snorm_runtime_uses : d16s8_runtime_uses;
        if (count.fetch_add(1, std::memory_order_relaxed) < 4) {
            std::printf("GOW3_MALI_FORMAT_RUNTIME guest=%s backing=%s "
                        "query_supported=%d required_features=%s size=%ux%u\n",
                        vk::to_string(info.pixel_format).c_str(),
                        vk::to_string(image_ci.format).c_str(),
                        int(image_format_properties.result == vk::Result::eSuccess),
                        vk::to_string(format_features).c_str(),
                        info.size.width, info.size.height);
        }
    }
    backing->image.Create(image_ci);
    // A hit reuses existing driver/VMA memory and must not be counted as a
    // fresh image_alloc_bc_mib allocation in future performance logs.
    if (Vulkan::MaliPerfStats::Enabled() && !backing->image.reused_from_pool)
        Vulkan::MaliPerfStats::RecordImageAllocation(info.props.is_block,
            info.pixel_format == vk::Format::eR32G32B32A32Uint,
            static_cast<uint64_t>(backing->image.size_bytes));
    if (Vulkan::MaliVisualTrace::Enabled(instance.GetPhysicalDevice().getProperties().vendorID)) {
        const auto n = Vulkan::MaliVisualTrace::Add(Vulkan::MaliVisualTrace::Counts::images_created);
        if (Vulkan::MaliVisualTrace::Sample(n))
            std::printf("GOW3_MALI_VISUAL event=image_create seq=%llu uid=%llu guest=%#llx size=%ux%ux%u guest_format=%s physical=%s mips=%u layers=%u depth=%d stencil=%d\n",
                        (unsigned long long)n, (unsigned long long)image_uid,
                        (unsigned long long)info.guest_address,
                        info.size.width, info.size.height, info.size.depth,
                        vk::to_string(info.pixel_format).c_str(),
                        vk::to_string(image_ci.format).c_str(),
                        image_ci.mipLevels, image_ci.arrayLayers,
                        int(info.props.is_depth), int(info.props.has_stencil));
    }

    Vulkan::SetObjectName(instance.GetDevice(), GetImage(),
                          "Image {}x{}x{} {} {} {:#x}:{:#x} L:{} M:{} S:{}", info.size.width,
                          info.size.height, info.size.depth, AmdGpu::NameOf(info.tile_mode),
                          vk::to_string(info.pixel_format), info.guest_address, info.guest_size,
                          info.resources.layers, info.resources.levels, info.num_samples);
}

Image::~Image() = default;

ImageView& Image::FindView(const ImageViewInfo& view_info, bool ensure_guest_samples) {
    if (ensure_guest_samples && backing->num_samples > 1 != info.num_samples > 1) {
        runtime->SetBackingSamples(this, info.num_samples);
    }
    const auto& view_infos = backing->image_view_infos;
    if (backing->last_view < view_infos.size() && view_infos[backing->last_view] == view_info) {
        return (*slot_image_views)[backing->image_view_ids[backing->last_view]];
    }
    const auto it = std::ranges::find(view_infos, view_info);
    if (it != view_infos.end()) {
        backing->last_view = static_cast<u32>(std::distance(view_infos.begin(), it));
        const auto view_id = backing->image_view_ids[backing->last_view];
        return (*slot_image_views)[view_id];
    }
    const auto view_id = slot_image_views->insert(runtime->GetInstance(), view_info, *this);
    backing->image_view_infos.emplace_back(view_info);
    backing->image_view_ids.emplace_back(view_id);
    return (*slot_image_views)[view_id];
}

void Image::GetBarriers(Barriers& barriers, vk::ImageLayout dst_layout, vk::AccessFlags2 dst_mask,
                        vk::PipelineStageFlags2 dst_stage,
                        std::optional<SubresourceRange> subres_range) {
    auto& last_state = backing->state;
    auto& subresource_states = backing->subresource_states;

    const bool needs_partial_transition =
        subres_range &&
        (subres_range->base != SubresourceBase{} || subres_range->extent != info.resources);
    const bool partially_transited = !subresource_states.empty();
    // Include attachment writes: the old three-flag mask would incorrectly
    // classify a color/depth write as a read and could drop a necessary WAR,
    // RAW or WAW barrier. Never elide a barrier involving any of these writes.
    constexpr vk::AccessFlags2 write_flags =
        vk::AccessFlagBits2::eTransferWrite |
        vk::AccessFlagBits2::eShaderWrite |
        vk::AccessFlagBits2::eMemoryWrite |
        vk::AccessFlagBits2::eColorAttachmentWrite |
        vk::AccessFlagBits2::eDepthStencilAttachmentWrite |
        vk::AccessFlagBits2::eHostWrite |
        vk::AccessFlagBits2::eTransformFeedbackWriteEXT;
    const bool upcoming_writes = static_cast<bool>(dst_mask & write_flags);
    if (upcoming_writes) ++gpu_write_epoch;
    // Keep the ORIGINAL attachment-write ordering policy unchanged. Same
    // attachment writes already run within a Vulkan render pass: adding an
    // explicit barrier on every draw would be a major G720 regression.
    // The broader mask above is only for deciding which reads can be elided.
    constexpr vk::AccessFlags2 legacy_hazard_mask =
        vk::AccessFlagBits2::eTransferWrite |
        vk::AccessFlagBits2::eShaderWrite |
        vk::AccessFlagBits2::eMemoryWrite;
    // A full-image access can collapse previously split subresources. Preserve
    // all read-only stages/accesses from those subresources for future writes.
    vk::AccessFlags2 preserved_read_access{};
    vk::PipelineStageFlags2 preserved_read_stages{};
    const auto note_read_elision = [](bool partial) {
        static thread_local u64 total = 0, subresource = 0;
        ++total;
        subresource += partial;
        // One log per 16K saved barriers, without the expensive perf recorder.
        if ((total & 16383ULL) == 0)
            std::printf("GOW3_MALI_IMAGE_RAR_ELIDED count=%llu subresource=%llu\n",
                        (unsigned long long)total, (unsigned long long)subresource);
    };

    // PanVK is a tile renderer: N separate barriers for the same image layout
    // transition incur N synchronization entries and may split tile work.
    // Only fold consecutive *identical* subresource hazards, preserving every
    // src/dst stage, access, layout, aspect and image handle. Never fold a
    // different mip/layer, layout or buffer dependency into the same barrier.
    const auto append_subresource_barrier = [&](vk::ImageMemoryBarrier2 barrier) {
        if (mali_read_only_elision && !barriers.empty()) {
            auto& previous = barriers.back();
            const bool same_dependency =
                previous.image == barrier.image &&
                previous.srcStageMask == barrier.srcStageMask &&
                previous.srcAccessMask == barrier.srcAccessMask &&
                previous.dstStageMask == barrier.dstStageMask &&
                previous.dstAccessMask == barrier.dstAccessMask &&
                previous.oldLayout == barrier.oldLayout &&
                previous.newLayout == barrier.newLayout &&
                previous.srcQueueFamilyIndex == barrier.srcQueueFamilyIndex &&
                previous.dstQueueFamilyIndex == barrier.dstQueueFamilyIndex &&
                previous.subresourceRange.aspectMask == barrier.subresourceRange.aspectMask;
            const auto& a = previous.subresourceRange;
            const auto& b = barrier.subresourceRange;
            if (same_dependency && a.baseMipLevel == b.baseMipLevel &&
                a.levelCount == 1 && b.levelCount == 1 &&
                a.layerCount != VK_REMAINING_ARRAY_LAYERS && b.layerCount == 1 &&
                a.baseArrayLayer + a.layerCount == b.baseArrayLayer) {
                previous.subresourceRange.layerCount += b.layerCount;
                return;
            }
            // Mip folding is valid only for identical whole layer ranges.
            if (same_dependency && a.baseArrayLayer == b.baseArrayLayer &&
                a.layerCount == b.layerCount &&
                a.layerCount != VK_REMAINING_ARRAY_LAYERS &&
                a.levelCount != VK_REMAINING_MIP_LEVELS && b.levelCount == 1 &&
                a.baseMipLevel + a.levelCount == b.baseMipLevel) {
                previous.subresourceRange.levelCount += b.levelCount;
                return;
            }
        }
        barriers.emplace_back(barrier);
    };

    if (needs_partial_transition || partially_transited) {
        if (!partially_transited) {
            subresource_states.resize(info.resources.levels * info.resources.layers);
            std::fill(subresource_states.begin(), subresource_states.end(), last_state);
        }

        // In case of partial transition, we need to change the specified subresources only.
        // Otherwise all subresources need to be set to the same state so we can use a full
        // resource transition for the next time.
        const auto mips =
            needs_partial_transition
                ? std::ranges::views::iota(subres_range->base.level,
                                           subres_range->base.level + subres_range->extent.levels)
                : std::views::iota(0u, info.resources.levels);
        const auto layers =
            needs_partial_transition
                ? std::ranges::views::iota(subres_range->base.layer,
                                           subres_range->base.layer + subres_range->extent.layers)
                : std::views::iota(0u, info.resources.layers);

        for (u32 mip : mips) {
            for (u32 layer : layers) {
                // NOTE: these loops may produce a lot of small barriers.
                // If this becomes a problem, we can optimize it by merging adjacent barriers.
                const auto subres_idx = mip * info.resources.layers + layer;
                ASSERT(subres_idx < subresource_states.size());
                auto& state = subresource_states[subres_idx];

                const bool previous_writes = static_cast<bool>(state.access_mask & write_flags);
                if (CanElideReadOnlyImageBarrier(
                        mali_read_only_elision, state.layout == dst_layout,
                        previous_writes, upcoming_writes)) {
                    // Do not emit a read-after-read barrier. Union the source
                    // stages/accesses so the NEXT write still sees every reader.
                    const bool removed_a_barrier = state.access_mask != dst_mask;
                    state.access_mask |= dst_mask;
                    state.pl_stage |= dst_stage;
                    if (!needs_partial_transition) {
                        preserved_read_access |= state.access_mask;
                        preserved_read_stages |= state.pl_stage;
                    }
                    if (removed_a_barrier) note_read_elision(true);
                    continue;
                }
                if (state.layout != dst_layout || state.access_mask != dst_mask ||
                    static_cast<bool>(state.access_mask & legacy_hazard_mask)) {
                    append_subresource_barrier(vk::ImageMemoryBarrier2{
                        .srcStageMask = state.pl_stage,
                        .srcAccessMask = state.access_mask,
                        .dstStageMask = dst_stage,
                        .dstAccessMask = dst_mask,
                        .oldLayout = state.layout,
                        .newLayout = dst_layout,
                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                        .image = GetImage(),
                        .subresourceRange{
                            .aspectMask = aspect_mask,
                            .baseMipLevel = mip,
                            .levelCount = 1,
                            .baseArrayLayer = layer,
                            .layerCount = 1,
                        },
                    });
                    state.layout = dst_layout;
                    state.access_mask = dst_mask;
                    state.pl_stage = dst_stage;
                } else if (mali_read_only_elision) {
                    state.pl_stage |= dst_stage;
                    if (!needs_partial_transition)
                        preserved_read_stages |= state.pl_stage;
                }
            }
        }

        if (!needs_partial_transition) {
            subresource_states.clear();
        }
    } else { // Full resource transition
        const bool previous_writes = static_cast<bool>(last_state.access_mask & write_flags);
        if (CanElideReadOnlyImageBarrier(
                mali_read_only_elision, last_state.layout == dst_layout,
                previous_writes, upcoming_writes)) {
            const bool removed_a_barrier = last_state.access_mask != dst_mask;
            last_state.access_mask |= dst_mask;
            last_state.pl_stage |= dst_stage;
            if (removed_a_barrier) note_read_elision(false);
            return;
        }
        if (last_state.layout == dst_layout && last_state.access_mask == dst_mask &&
            !static_cast<bool>(last_state.access_mask & legacy_hazard_mask)) {
            if (mali_read_only_elision) last_state.pl_stage |= dst_stage;
            return;
        }

        barriers.emplace_back(vk::ImageMemoryBarrier2{
            .srcStageMask = last_state.pl_stage,
            .srcAccessMask = last_state.access_mask,
            .dstStageMask = dst_stage,
            .dstAccessMask = dst_mask,
            .oldLayout = last_state.layout,
            .newLayout = dst_layout,
            .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
            .image = GetImage(),
            .subresourceRange{
                .aspectMask = aspect_mask,
                .baseMipLevel = 0,
                .levelCount = VK_REMAINING_MIP_LEVELS,
                .baseArrayLayer = 0,
                .layerCount = VK_REMAINING_ARRAY_LAYERS,
            },
        });
    }

    last_state.layout = dst_layout;
    last_state.access_mask = dst_mask | preserved_read_access;
    last_state.pl_stage = dst_stage | preserved_read_stages;
}

} // namespace VideoCore
