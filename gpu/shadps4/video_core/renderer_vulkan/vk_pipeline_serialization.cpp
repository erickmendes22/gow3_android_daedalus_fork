// SPDX-FileCopyrightText: Copyright 2025-2026 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <algorithm>
#include <charconv>
#include "common/hash.h"
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <mutex>
#include <shared_mutex>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <fstream>
#include <map>
#ifdef _WIN32
#include <windows.h>
#endif
#include "common/serdes.h"
#include "common/scope_exit.h"
#include "video_core/renderer_vulkan/vk_pipeline_serialization.h"
#include "common/thread.h"
#include "gow3_overlay.h"
#include "core/emulator_settings.h"
#include "shader_recompiler/frontend/fetch_shader.h"
#include "shader_recompiler/info.h"
#include "video_core/cache_storage.h"
#include "video_core/renderer_vulkan/vk_instance.h"
#include "video_core/renderer_vulkan/vk_pipeline_cache.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/vk_warmup_inbox.h"

namespace Serialization {
/* You should increment versions below once corresponding serialization scheme is changed. */
static const u32 ShaderBinaryVersion = 10u + 16u * u32(Shader::UniformBufferLevel()); // atomic DMA fault bitmap; reject old SPIR-V
static const u32 ShaderMetaVersion = 10u + 16u * u32(Shader::UniformBufferLevel()); // gow3: explicit resource-list serialization; v7 stored stale small_vector pointers
static const u32 PipelineKeyVersion = 8u + 16u * u32(Shader::UniformBufferLevel()); // gow3: Info layout (ImageResource::needs_native)
} // namespace Serialization

namespace Vulkan {

// Dynamic-mip image descriptor counts depend on live guest user data. A stored
// Shader::Info has no valid SHARP backing: defer such pipeline keys until a real
// draw/dispatch instead of reconstructing an incorrect layout or dereferencing
// an address from a previous guest session.
static bool NeedsLiveImageSharpForLayout(const Shader::Info* info) {
    return info && std::ranges::any_of(info->images, [](const Shader::ImageResource& image) {
        return image.mip_fallback_mode == Shader::MipStorageFallbackMode::DynamicIndex;
    });
}

namespace PipelineBinaryCache {
bool ValidKey(const Key& key) {
    return !key.empty() && key.size() <= VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR;
}
std::vector<u8> Encode(const Key& global, const Key& pipeline, u64 graphics_hash,
                       const std::vector<Binary>& binaries) {
    if (!ValidKey(global) || !ValidKey(pipeline) || binaries.empty() ||
        binaries.size() > MaxBinaries) {
        return {};
    }
    std::vector<u8> bytes;
    const auto append = [&](const auto& value) {
        const auto* p = reinterpret_cast<const u8*>(&value);
        bytes.insert(bytes.end(), p, p + sizeof(value));
    };
    const auto blob = [&](const auto& data) {
        append(u32(data.size()));
        bytes.insert(bytes.end(), data.begin(), data.end());
    };
    append(u32{0x31425047}); // GPB1, little-endian Windows/Linux cache format.
    append(u32{1});
    append(graphics_hash);
    blob(global);
    blob(pipeline);
    append(u32(binaries.size()));
    for (const auto& binary : binaries) {
        if (!ValidKey(binary.key) || binary.data.empty() || binary.data.size() > MaxFileSize ||
            bytes.size() + binary.key.size() + binary.data.size() + 16 > MaxFileSize) {
            return {};
        }
        blob(binary.key);
        blob(binary.data);
    }
    append(u64{XXH3_64bits(bytes.data(), bytes.size())});
    return bytes;
}
std::optional<std::vector<Binary>> Decode(std::span<const u8> bytes, const Key& global,
                                          const Key& pipeline, u64 graphics_hash) {
    if (bytes.size() < 8 || bytes.size() > MaxFileSize || !ValidKey(global) ||
        !ValidKey(pipeline)) {
        return std::nullopt;
    }
    u64 checksum;
    std::memcpy(&checksum, bytes.data() + bytes.size() - 8, 8);
    bytes = bytes.first(bytes.size() - 8);
    if (checksum != XXH3_64bits(bytes.data(), bytes.size())) {
        return std::nullopt;
    }
    size_t offset = 0;
    const auto read = [&](auto& value) {
        if (sizeof(value) > bytes.size() - offset) {
            return false;
        }
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        offset += sizeof(value);
        return true;
    };
    const auto blob = [&](auto& data, size_t limit) {
        u32 size;
        if (!read(size) || !size || size > limit || size > bytes.size() - offset) {
            return false;
        }
        data.assign(bytes.begin() + offset, bytes.begin() + offset + size);
        offset += size;
        return true;
    };
    u32 magic, version, count;
    u64 stored_hash;
    Key stored_global, stored_pipeline;
    if (!read(magic) || magic != 0x31425047 || !read(version) || version != 1 ||
        !read(stored_hash) || stored_hash != graphics_hash || !blob(stored_global, 32) ||
        stored_global != global || !blob(stored_pipeline, 32) || stored_pipeline != pipeline ||
        !read(count) || !count || count > MaxBinaries) {
        return std::nullopt;
    }
    std::vector<Binary> binaries(count);
    for (auto& binary : binaries) {
        if (!blob(binary.key, 32) || !blob(binary.data, MaxFileSize)) {
            return std::nullopt;
        }
    }
    return offset == bytes.size() ? std::optional{std::move(binaries)} : std::nullopt;
}
bool Save(const std::filesystem::path& file, std::span<const u8> bytes) {
    if (bytes.empty() || bytes.size() > MaxFileSize) {
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error) {
        return false;
    }
    // Unique siblings avoid concurrent writers truncating one another's temporary data.
    static std::atomic<u64> sequence{0};
    auto temp = file;
    temp += "." + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) +
            "." + std::to_string(sequence++) + ".tmp";
    bool written = false;
    {
        std::ofstream stream(temp, std::ios::binary | std::ios::trunc);
        if (stream) {
            stream.write(reinterpret_cast<const char*>(bytes.data()), bytes.size());
            stream.flush();
            written = bool(stream);
            stream.close();
            written = written && !stream.fail();
        }
    }
    bool renamed = false;
    if (written) {
#ifdef _WIN32
        renamed = MoveFileExW(temp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
#else
        std::filesystem::rename(temp, file, error);
        renamed = !error;
#endif
    }
    if (!renamed) {
        std::filesystem::remove(temp, error);
    }
    return renamed;
}
std::optional<std::vector<Binary>> Load(const std::filesystem::path& file, const Key& global,
                                        const Key& pipeline, u64 graphics_hash) {
    std::ifstream stream(file, std::ios::binary | std::ios::ate);
    if (!stream) {
        return std::nullopt;
    }
    const auto size = stream.tellg();
    if (size <= 0 || size > std::streamoff(MaxFileSize)) {
        return std::nullopt;
    }
    std::vector<u8> bytes(static_cast<size_t>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) {
        return std::nullopt;
    }
    return Decode(bytes, global, pipeline, graphics_hash);
}
} // namespace PipelineBinaryCache

namespace {
std::atomic<u64> binary_hits{}, binary_misses{}, binary_rejected{}, binary_saved{}, binary_errors{};
std::atomic<u64> binary_restore_ns{}, binary_compile_ns{};
std::atomic<u64> binary_restore_calls{}, binary_compile_calls{};
std::atomic<u64> binary_key_ns{}, binary_load_ns{}, binary_handles_ns{};
u64 ElapsedNs(std::chrono::steady_clock::time_point started) {
    return u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::steady_clock::now() - started).count());
}
PipelineBinaryCache::Key BinaryKey(const vk::PipelineBinaryKeyKHR& key) {
    if (!key.keySize || key.keySize > VK_MAX_PIPELINE_BINARY_KEY_SIZE_KHR) {
        return {};
    }
    return {key.key.begin(), key.key.begin() + key.keySize};
}

std::optional<std::vector<PipelineBinaryCache::Binary>> LoadLegacyBinary(
    const std::filesystem::path& directory, const std::string& name,
    const PipelineBinaryCache::Key& global, const PipelineBinaryCache::Key& pipeline) {
    using Index = std::unordered_multimap<std::string, std::pair<std::filesystem::path, u64>>;
    static std::mutex mutex;
    static std::map<std::filesystem::path, Index> indexes;
    std::vector<std::pair<std::filesystem::path, u64>> candidates;
    {
        std::scoped_lock lock{mutex};
        auto [it, inserted] = indexes.try_emplace(directory);
        if (inserted) {
            std::error_code error;
            for (std::filesystem::directory_iterator files(directory, error), end;
                 !error && files != end; files.increment(error)) {
                const auto stem = files->path().stem().string();
                if (files->path().extension() != ".bin" || stem.size() < 18 || stem[16] != '_') {
                    continue;
                }
                try {
                    size_t used = 0;
                    const auto hash = std::stoull(stem.substr(0, 16), &used, 16);
                    if (used == 16) {
                        it->second.emplace(stem.substr(17), std::pair{files->path(), hash});
                    }
                } catch (const std::exception&) {
                }
            }
        }
        const auto [first, last] = it->second.equal_range(name);
        for (auto entry = first; entry != last; ++entry) {
            candidates.push_back(entry->second);
        }
    }
    for (const auto& [file, hash] : candidates) {
        if (auto binaries = PipelineBinaryCache::Load(file, global, pipeline, hash)) {
            return binaries;
        }
    }
    return std::nullopt;
}
} // namespace

void ReportPipelineBinaryCache() {
    const auto hits = binary_hits.load();
    const auto misses = binary_misses.load();
    std::printf("Pipeline binary cache: %llu hits, %llu compiled, %llu rejected, %llu saved, "
                "%llu cache errors (restore %.3f ms, compile %.3f ms each)\n",
                static_cast<unsigned long long>(hits), static_cast<unsigned long long>(misses),
                static_cast<unsigned long long>(binary_rejected.load()),
                static_cast<unsigned long long>(binary_saved.load()),
                static_cast<unsigned long long>(binary_errors.load()),
                binary_restore_ns.load() / 1e6 / std::max(u64{1}, binary_restore_calls.load()),
                binary_compile_ns.load() / 1e6 / std::max(u64{1}, binary_compile_calls.load()));
}

vk::ResultValue<vk::UniquePipeline> CreateCachedGraphicsPipeline(
    vk::Device device, vk::PipelineCache cache, const vk::GraphicsPipelineCreateInfo& info,
    const GraphicsPipelineKey& key, const vk::PipelineBinaryKeyKHR& global_key,
    const std::filesystem::path& directory) {
    using namespace PipelineBinaryCache;
    const auto& dispatch = VULKAN_HPP_DEFAULT_DISPATCHER;
    const bool enabled = global_key.keySize && EmulatorSettings.IsPipelineCacheEnabled();
    const auto create = [&](vk::PipelineCache used_cache, const auto& used_info, bool restored) {
        const auto started = std::chrono::steady_clock::now();
        auto result = device.createGraphicsPipelineUnique(used_cache, used_info);
        const auto ns = u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                std::chrono::steady_clock::now() - started)
                                .count());
        extern std::atomic<u64> g_gow3_pipeline_driver_ns;
        g_gow3_pipeline_driver_ns += ns;
        if (enabled) {
            (restored ? binary_restore_ns : binary_compile_ns) += ns;
            ++(restored ? binary_restore_calls : binary_compile_calls);
        }
        return result;
    };
    if (!enabled) {
        return create(cache, info, false);
    }
    SCOPE_EXIT {
        const auto count = binary_hits.load() + binary_misses.load();
        if (count && count % 256 == 0) {
            ReportPipelineBinaryCache();
        }
    };
    const auto global = BinaryKey(global_key);
    vk::PipelineCreateFlags2CreateInfoKHR flags{
        .pNext = info.pNext,
        .flags = vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)} |
                 vk::PipelineCreateFlagBits2::eCaptureDataKHR,
    };
    auto captured_info = info;
    captured_info.pNext = &flags;
    vk::PipelineCreateInfoKHR key_info{.pNext = &captured_info};
    vk::PipelineBinaryKeyKHR pipeline_key;
    const auto key_started = std::chrono::steady_clock::now();
    const auto key_result = device.getPipelineKeyKHR(&key_info, &pipeline_key);
    binary_key_ns += ElapsedNs(key_started);
    if (key_result != vk::Result::eSuccess ||
        !ValidKey(global) || !ValidKey(BinaryKey(pipeline_key))) {
        ++binary_errors;
        ++binary_misses;
        return create(cache, info, false);
    }
    const auto pipeline_id = BinaryKey(pipeline_key);
    std::string name;
    for (const auto byte : pipeline_id) {
        name += fmt::format("{:02x}", byte);
    }
    // The driver key identifies the pipeline independently of emulator draw-state keys.
    const auto file = directory / (name + ".bin");
    std::vector<VkPipelineBinaryKHR> handles;
    const auto destroy = [&] {
        for (auto handle : handles) {
            if (handle) {
                dispatch.vkDestroyPipelineBinaryKHR(device, handle, nullptr);
            }
        }
        handles.clear();
    };
    SCOPE_EXIT { destroy(); };
    try {
        const auto load_started = std::chrono::steady_clock::now();
        auto binaries = Load(file, global, pipeline_id, 0);
        if (!binaries) {
            binaries = LoadLegacyBinary(directory, name, global, pipeline_id);
            if (binaries) {
                Save(file, Encode(global, pipeline_id, 0, *binaries));
            }
        }
        binary_load_ns += ElapsedNs(load_started);
        if (binaries) {
            std::vector<VkPipelineBinaryKeyKHR> keys(binaries->size());
            std::vector<VkPipelineBinaryDataKHR> data(binaries->size());
            for (size_t i = 0; i < binaries->size(); ++i) {
                keys[i].sType = VK_STRUCTURE_TYPE_PIPELINE_BINARY_KEY_KHR;
                keys[i].keySize = u32((*binaries)[i].key.size());
                std::ranges::copy((*binaries)[i].key, keys[i].key);
                data[i] = {(*binaries)[i].data.size(), (*binaries)[i].data.data()};
            }
            VkPipelineBinaryKeysAndDataKHR stored{u32(keys.size()), keys.data(), data.data()};
            VkPipelineBinaryCreateInfoKHR binary_info{
                VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR};
            binary_info.pKeysAndDataInfo = &stored;
            handles.resize(keys.size());
            VkPipelineBinaryHandlesInfoKHR output{
                VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR};
            output.pipelineBinaryCount = u32(handles.size());
            output.pPipelineBinaries = handles.data();
            const auto handles_started = std::chrono::steady_clock::now();
            const auto handles_result =
                dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output);
            binary_handles_ns += ElapsedNs(handles_started);
            if (handles_result == VK_SUCCESS) {
                VkPipelineBinaryInfoKHR restored{VK_STRUCTURE_TYPE_PIPELINE_BINARY_INFO_KHR};
                restored.pNext = &flags;
                restored.binaryCount = u32(handles.size());
                restored.pPipelineBinaries = handles.data();
                // CAPTURE_DATA is only for compilation, never for binary-backed creation.
                flags.flags =
                    vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)};
                auto restored_info = info;
                restored_info.pNext = &restored;
                auto result = create(nullptr, restored_info, true);
                if (result.result == vk::Result::eSuccess) {
                    ++binary_hits;
                    return result;
                }
            }
            ++binary_rejected;
            destroy();
        }
    } catch (const std::exception&) {
        ++binary_errors;
        destroy();
    }
    ++binary_misses;
    flags.flags = vk::PipelineCreateFlags2{static_cast<VkPipelineCreateFlags>(info.flags)} |
                  vk::PipelineCreateFlagBits2::eCaptureDataKHR;
    auto result = create(nullptr, captured_info, false);
    if (result.result != vk::Result::eSuccess) {
        ++binary_errors;
        return create(cache, info, false);
    }
    VkReleaseCapturedPipelineDataInfoKHR release{
        VK_STRUCTURE_TYPE_RELEASE_CAPTURED_PIPELINE_DATA_INFO_KHR};
    release.pipeline = *result.value;
    SCOPE_EXIT {
        if (dispatch.vkReleaseCapturedPipelineDataKHR(device, &release, nullptr) != VK_SUCCESS) {
            ++binary_errors;
        }
    };
    try {
        VkPipelineBinaryCreateInfoKHR binary_info{
            VK_STRUCTURE_TYPE_PIPELINE_BINARY_CREATE_INFO_KHR};
        binary_info.pipeline = *result.value;
        VkPipelineBinaryHandlesInfoKHR output{VK_STRUCTURE_TYPE_PIPELINE_BINARY_HANDLES_INFO_KHR};
        if (dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output) !=
                VK_SUCCESS ||
            !output.pipelineBinaryCount || output.pipelineBinaryCount > MaxBinaries) {
            ++binary_errors;
            return result;
        }
        handles.resize(output.pipelineBinaryCount);
        output.pPipelineBinaries = handles.data();
        if (dispatch.vkCreatePipelineBinariesKHR(device, &binary_info, nullptr, &output) !=
            VK_SUCCESS) {
            ++binary_errors;
            return result;
        }
        std::vector<Binary> binaries;
        size_t total_size = 0;
        for (const auto handle : handles) {
            VkPipelineBinaryDataInfoKHR data_info{VK_STRUCTURE_TYPE_PIPELINE_BINARY_DATA_INFO_KHR};
            data_info.pipelineBinary = handle;
            vk::PipelineBinaryKeyKHR binary_key;
            size_t size = 0;
            auto* raw_key = reinterpret_cast<VkPipelineBinaryKeyKHR*>(&binary_key);
            if (dispatch.vkGetPipelineBinaryDataKHR(device, &data_info, raw_key, &size, nullptr) !=
                    VK_SUCCESS ||
                !size || size > MaxFileSize || total_size + size > MaxFileSize ||
                !ValidKey(BinaryKey(binary_key))) {
                ++binary_errors;
                return result;
            }
            total_size += size;
            Binary binary{BinaryKey(binary_key), std::vector<u8>(size)};
            if (dispatch.vkGetPipelineBinaryDataKHR(device, &data_info, raw_key, &size,
                                                    binary.data.data()) != VK_SUCCESS ||
                size > binary.data.size()) {
                ++binary_errors;
                return result;
            }
            binary.key = BinaryKey(binary_key);
            binary.data.resize(size);
            binaries.push_back(std::move(binary));
        }
        const auto encoded = Encode(global, pipeline_id, 0, binaries);
        if (Save(file, encoded)) {
            ++binary_saved;
        } else {
            ++binary_errors;
        }
    } catch (const std::exception&) {
        ++binary_errors;
    }
    return result;
}

// gow3: GOW3_PARALLEL_WARMUP=1. The cache store is still read and the shader modules created in
// order on the calling thread (program_cache and its permutation checks are not thread-safe);
// only the pipeline objects, the slow part, are built here. The runtime compiler builds
// pipelines on worker threads the same way (vk_pipeline_cache.cpp).
struct PipelineCache::WarmupPool {
    explicit WarmupPool(u32 count, bool low_priority = false) {
        for (u32 i = 0; i < count; ++i) {
            threads.emplace_back([this, low_priority] {
                if (low_priority) {
                    Common::SetCurrentThreadName("GoW3:ShaderWarmup");
                    Common::SetCurrentThreadPriority(Common::ThreadPriority::Low);
                }
                Run();
            });
        }
    }
    ~WarmupPool() {
        {
            std::scoped_lock lock{mutex};
            jobs.clear(); // only the running ones finish
            closing = true;
        }
        cv.notify_all();
        for (auto& thread : threads) {
            thread.join();
        }
    }
    void Push(std::function<bool()> job) {
        {
            std::scoped_lock lock{mutex};
            jobs.push_back(std::move(job));
        }
        cv.notify_one();
    }
    /// Waits for every job; `tick` runs on this thread meanwhile (the loading screen).
    void Wait(const std::function<void()>& tick) {
        std::unique_lock lock{mutex};
        while (!jobs.empty() || running) {
            idle.wait_for(lock, std::chrono::milliseconds(50));
            lock.unlock();
            tick();
            lock.lock();
        }
    }
    /// Drops the queued jobs and waits for the running ones; the threads stay parked.
    void Drain() {
        std::unique_lock lock{mutex};
        jobs.clear();
        idle.wait(lock, [this] { return running == 0; });
    }
    bool Idle() {
        std::scoped_lock lock{mutex};
        return jobs.empty() && !running;
    }
    static u32 Threads() {
        const char* env = std::getenv("GOW3_PARALLEL_WARMUP");
        if (!env || !*env || *env == '0') {
            return 0;
        }
        const u32 cores = std::max(1u, std::thread::hardware_concurrency());
        return std::clamp(cores > 2 ? cores - 2 : 1u, 1u, 6u);
    }

    std::atomic<u32> built{0};
    std::atomic<u32> failed{0};

private:
    void Run() {
        std::unique_lock lock{mutex};
        while (true) {
            cv.wait(lock, [this] { return closing || !jobs.empty(); });
            if (jobs.empty()) {
                return;
            }
            auto job = std::move(jobs.front());
            jobs.pop_front();
            ++running;
            lock.unlock();
            bool ok = false;
            try {
                ok = job();
            } catch (const std::exception& e) {
                LOG_ERROR(Render_Vulkan, "gow3: warm-up pipeline failed: {}", e.what());
            } catch (...) {
                LOG_ERROR(Render_Vulkan, "gow3: warm-up pipeline failed");
            }
            (ok ? built : failed).fetch_add(1, std::memory_order_relaxed);
            lock.lock();
            --running;
            idle.notify_all();
        }
    }

    std::mutex mutex;
    std::condition_variable cv, idle;
    std::deque<std::function<bool()>> jobs;
    std::vector<std::thread> threads;
    u32 running = 0;
    bool closing = false;
};

void RegisterPipelineData(const ComputePipelineKey& key,
                          ComputePipeline::SerializationSupport& sdata) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar{};
    Serialization::Writer pldata{ar};

    pldata.Write(Serialization::PipelineKeyVersion);
    pldata.Write(u32{1}); // compute

    key.Serialize(ar);
    sdata.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::PipelineKey,
                                       fmt::format("c_{:#018x}", key.value), ar.TakeOff());
}

void RegisterPipelineData(const GraphicsPipelineKey& key, u64 hash,
                          GraphicsPipeline::SerializationSupport& sdata) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar{};
    Serialization::Writer pldata{ar};

    pldata.Write(Serialization::PipelineKeyVersion);
    pldata.Write(u32{0}); // graphics

    key.Serialize(ar);
    sdata.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::PipelineKey,
                                       fmt::format("g_{:#018x}", hash), ar.TakeOff());
}

void RegisterShaderMeta(const Shader::Info& info,
                        const std::optional<Shader::Gcn::FetchShaderData>& fetch_shader_data,
                        const Shader::StageSpecialization& spec, size_t perm_hash,
                        size_t perm_idx) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Serialization::Archive ar;
    Serialization::Writer meta{ar};

    meta.Write(Serialization::ShaderMetaVersion);
    meta.Write(Serialization::ShaderBinaryVersion);

    meta.Write(perm_hash);
    meta.Write(perm_idx);

    spec.Serialize(ar);
    info.Serialize(ar);

    Storage::DataBase::Instance().Save(Storage::BlobType::ShaderMeta,
                                       fmt::format("{:#018x}", perm_hash), ar.TakeOff());
}

void RegisterShaderBinary(std::vector<u32>&& spv, u64 pgm_hash, size_t perm_idx) {
    if (!Storage::DataBase::Instance().IsOpened()) {
        return;
    }

    Storage::DataBase::Instance().Save(Storage::BlobType::ShaderBinary,
                                       fmt::format("{:#018x}_{}", pgm_hash, perm_idx),
                                       std::move(spv));
}

bool LoadShaderMeta(Serialization::Archive& ar, Shader::Info& info,
                    std::optional<Shader::Gcn::FetchShaderData>& fetch_shader_data,
                    Shader::StageSpecialization& spec, size_t& perm_idx) {
    Serialization::Reader meta{ar};

    u32 meta_version{};
    meta.Read(meta_version);
    if (meta_version != Serialization::ShaderMetaVersion) {
        return false;
    }

    u32 binary_version{};
    meta.Read(binary_version);
    if (binary_version != Serialization::ShaderBinaryVersion) {
        return false;
    }

    u64 perm_hash_ar{};
    meta.Read(perm_hash_ar);
    meta.Read(perm_idx);

    if (!spec.Deserialize(ar) || !info.Deserialize(ar)) {
        return false;
    }

    // Motion vertex shaders embed session-local buffer device addresses. They must be
    // recompiled for the current allocation, never loaded from a previous process.
    if (info.hw_stage == Shader::HwStage::Vertex && spec.runtime_info.hw.vs.motion_vectors) {
        return false;
    }

    fetch_shader_data = spec.fetch_shader_data;
    return true;
}

void ComputePipelineKey::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer key{ar};
    key.Write(value);
}

bool ComputePipelineKey::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader key{ar};
    key.Read(value);
    return true;
}

void ComputePipeline::SerializationSupport::Serialize(Serialization::Archive& ar) const {
    // Nothing here yet
    return;
}

bool ComputePipeline::SerializationSupport::Deserialize(Serialization::Archive& ar) {
    // Nothing here yet
    return true;
}

bool PipelineCache::LoadComputePipeline(Serialization::Archive& ar) {
    compute_key.Deserialize(ar);

    ComputePipeline::SerializationSupport sdata{};
    sdata.Deserialize(ar);

    std::vector<u8> meta_blob;
    Storage::DataBase::Instance().Load(Storage::BlobType::ShaderMeta,
                                       fmt::format("{:#018x}", compute_key.value), meta_blob);
    if (meta_blob.empty()) {
        return false;
    }

    Serialization::Archive meta_ar{std::move(meta_blob)};

    if (!LoadPipelineStage(meta_ar, 0)) {
        return false;
    }
    if (NeedsLiveImageSharpForLayout(sel.infos[0])) {
        // Rebuild with live guest user data at dispatch time.
        sel.infos.fill(nullptr);
        sel.modules.fill(nullptr);
        return false;
    }

    const auto [it, is_new] = compute_pipelines.try_emplace(compute_key);
    ASSERT(is_new);

    if (warmup_pool) {
        // The slot stays null until WarmUp moves the built pipeline in (the map may rehash).
        warmup_pool->Push([this, key = compute_key, info = sel.infos[0], module = sel.modules[0],
                           sdata]() mutable {
            auto pipeline = std::make_unique<ComputePipeline>(instance, scheduler, desc_heap,
                                                              profile, *pipeline_cache, key, *info,
                                                              module, sdata, true);
            std::scoped_lock lock{warmup_results_mutex};
            warmup_compute.emplace_back(key, std::move(pipeline));
            return true;
        });
    } else {
        it.value() = std::make_unique<ComputePipeline>(instance, scheduler, desc_heap, profile,
                                                       *pipeline_cache, compute_key,
                                                       *sel.infos[0], sel.modules[0], sdata, true);
    }

    sel.infos.fill(nullptr);
    sel.modules.fill(nullptr);

    return true;
}

void GraphicsPipelineKey::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer key{ar};

    key.Write(this, sizeof(*this));
}

bool GraphicsPipelineKey::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader key{ar};

    key.Read(this, sizeof(*this));
    return true;
}

void GraphicsPipeline::SerializationSupport::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer sdata{ar};

    sdata.Write(&vertex_attributes, sizeof(vertex_attributes));
    sdata.Write(&vertex_bindings, sizeof(vertex_bindings));
    sdata.Write(&divisors, sizeof(divisors));
    sdata.Write(multisampling);
    sdata.Write(tcs);
    sdata.Write(tes);
}

bool GraphicsPipeline::SerializationSupport::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader sdata{ar};

    sdata.Read(&vertex_attributes, sizeof(vertex_attributes));
    sdata.Read(&vertex_bindings, sizeof(vertex_bindings));
    sdata.Read(&divisors, sizeof(divisors));
    sdata.Read(multisampling);
    sdata.Read(tcs);
    sdata.Read(tes);
    return true;
}

bool PipelineCache::LoadGraphicsPipeline(Serialization::Archive& ar) {
    sel.graphics_key.Deserialize(ar);

    GraphicsPipeline::SerializationSupport sdata{};
    sdata.Deserialize(ar);

    for (int stage_idx = 0; stage_idx < MaxShaderStages; ++stage_idx) {
        const auto& hash = sel.graphics_key.stage_hashes[stage_idx];
        if (!hash) {
            continue;
        }

        std::vector<u8> meta_blob;
        Storage::DataBase::Instance().Load(Storage::BlobType::ShaderMeta,
                                           fmt::format("{:#018x}", hash), meta_blob);
        if (meta_blob.empty()) {
            return false;
        }

        Serialization::Archive meta_ar{std::move(meta_blob)};

        if (!LoadPipelineStage(meta_ar, stage_idx)) {
            return false;
        }
    }

    if (std::ranges::any_of(sel.infos, NeedsLiveImageSharpForLayout)) {
        // Dynamic-mip layouts cannot be inferred from persisted shader metadata.
        sel.infos.fill(nullptr);
        sel.modules.fill(nullptr);
        sel.fetch_shader.reset();
        return false;
    }

    const auto [it, is_new] = graphics_pipelines.try_emplace(sel.graphics_key);
    ASSERT(is_new);

    if (warmup_pool) {
        warmup_pool->Push([this, key = sel.graphics_key, infos = sel.infos,
                           runtime_infos = sel.runtime_infos, fetch = sel.fetch_shader,
                           modules = sel.modules, sdata]() mutable {
            auto pipeline = std::make_unique<GraphicsPipeline>(
                instance, scheduler, desc_heap, profile, key, *pipeline_cache, infos,
                runtime_infos, fetch, modules, sdata, true);
            std::scoped_lock lock{warmup_results_mutex};
            warmup_graphics.emplace_back(key, std::move(pipeline));
            return true;
        });
    } else {
        it.value() = std::make_unique<GraphicsPipeline>(
            instance, scheduler, desc_heap, profile, sel.graphics_key, *pipeline_cache, sel.infos,
            sel.runtime_infos, sel.fetch_shader, sel.modules, sdata, true);
    }

    sel.infos.fill(nullptr);
    sel.modules.fill(nullptr);
    sel.fetch_shader.reset();

    return true;
}

bool PipelineCache::LoadPipelineStage(Serialization::Archive& ar, size_t stage) {
    auto program = std::make_unique<Program>();
    Shader::StageSpecialization spec{};
    spec.info = &program->info;
    size_t perm_idx{};
    if (!LoadShaderMeta(ar, program->info, sel.fetch_shader, spec, perm_idx)) {
        return false;
    }

    std::vector<u32> spv{};
    Storage::DataBase::Instance().Load(Storage::BlobType::ShaderBinary,
                                       fmt::format("{:#018x}_{}", program->info.pgm_hash, perm_idx),
                                       spv);
    if (spv.empty()) {
        return false;
    }

    // Permutation hash depends on shader variation index. To prevent collisions, we need insert it
    // at the exact position rather than append

    vk::ShaderModule module{};

    auto [it_pgm, new_program] = program_cache.try_emplace(program->info.pgm_hash);
    if (new_program) {
        module = CompileSPV(spv, instance.GetDevice());
        it_pgm.value() = std::move(program);
    } else {
        const auto& it = std::ranges::find(it_pgm.value()->modules, spec, &Program::Module::spec);
        if (it != it_pgm.value()->modules.end()) {
            // A matching permutation is valid only at its original index. A different index means
            // the store holds entries from more than one cache generation, so this pipeline is
            // left to compile at runtime.
            const auto idx = std::distance(it_pgm.value()->modules.begin(), it);
            if (perm_idx != idx) {
                LOG_WARNING(Render_Vulkan,
                            "Cached permutation {} of {}_{:x} conflicts with index {}, skipping "
                            "preload",
                            perm_idx, program->info.hw_stage, program->info.pgm_hash, idx);
                return false;
            }
            module = it->module;
        } else {
            module = CompileSPV(spv, instance.GetDevice());
        }
    }
    it_pgm.value()->InsertPermut(module, std::move(spec), perm_idx);

    sel.infos[stage] = &it_pgm.value()->info;
    sel.modules[stage] = module;

    return true;
}

bool PipelineCache::CheckCacheProfile() {
    if (!EmulatorSettings.IsPipelineCacheEnabled()) {
        return false;
    }

    auto& db = Storage::DataBase::Instance();
    db.Open();
    if (!db.IsOpened()) return false;

    // A matching Shader::Profile does not imply compatible serialized
    // resources: v7 raw-copied Boost small_vector internal pointers, and
    // v8 correctly reconstructs them. Old v7 .meta + .key files caused
    // 276 reads with ZERO warmed pipelines despite a compatible driver cache.
    // Rotate only the metadata/key/SPIR-V database; do not touch the
    // independent, already restored Vulkan driver pipeline cache.
    const bool mali_schema = !EmulatorSettings.IsPipelineCacheArchived() &&
        std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    const std::array<u32, 3> schema{
        Serialization::ShaderMetaVersion,
        Serialization::ShaderBinaryVersion,
        Serialization::PipelineKeyVersion,
    };
    const auto save_profile_and_schema = [&] {
        db.FinishPreload();
        std::vector<u8> refreshed_profile(sizeof(profile));
        std::memcpy(refreshed_profile.data(), &profile, sizeof(profile));
        db.Save(Storage::BlobType::ShaderProfile, "profile", std::move(refreshed_profile));
        if (mali_schema) {
            std::vector<u8> bytes(sizeof(schema));
            std::memcpy(bytes.data(), schema.data(), sizeof(schema));
            db.Save(Storage::BlobType::ShaderProfile, "gow3-cache-schema", std::move(bytes));
        }
    };

    const auto restore_compatible_generation = [&] {
        if (!mali_schema) {
            return false;
        }
        std::vector<u8> current_profile(sizeof(profile));
        std::memcpy(current_profile.data(), &profile, sizeof(profile));
        std::vector<u8> current_schema(sizeof(schema));
        std::memcpy(current_schema.data(), schema.data(), sizeof(schema));
        return db.RestoreCompatibleArchive(current_profile, current_schema);
    };

    std::vector<u8> profile_data{};
    db.Load(Storage::BlobType::ShaderProfile, "profile", profile_data);
    if (profile_data.empty()) {
        // A first run with a different PanVK hash has its own empty cache
        // directory. No cache was wiped merely because profile.bin is absent.
        // A previous interrupted run, however, may have archived a matching
        // generation; recover only when BOTH profile and shader schema match.
        const bool has_orphan_blobs =
            !EmulatorSettings.IsPipelineCacheArchived() &&
            (db.CountBlobs(Storage::BlobType::PipelineKey) != 0 ||
             db.CountBlobs(Storage::BlobType::ShaderMeta) != 0);
        if (has_orphan_blobs) {
            // Never stamp an unverified/old .key + .meta with a new profile.
            if (!db.ArchiveIncompatibleCache()) {
                LOG_ERROR(Render, "Missing shader profile with orphan blobs; preserving existing cache");
                return false;
            }
        }
        if (restore_compatible_generation()) {
            std::printf("GOW3_MALI_SHADER_CACHE status=restored-compatible-archive orphan_blobs=%d\n",
                        int(has_orphan_blobs));
            return true;
        }
        if (mali_schema) {
            std::printf("GOW3_MALI_SHADER_CACHE status=new-profile orphan_blobs=%d "
                        "old_generations_preserved=1\n", int(has_orphan_blobs));
        }
        save_profile_and_schema();
        return false;
    }
    if (profile_data.size() != sizeof(Shader::Profile)) {
        LOG_WARNING(Render, "Pipeline cache profile has unexpected size ({} != {})",
                    profile_data.size(), sizeof(Shader::Profile));
    }
    Shader::Profile cached_profile{};
    if (profile_data.size() == sizeof(Shader::Profile)) {
        std::memcpy(&cached_profile, profile_data.data(), sizeof(cached_profile));
    }
    if (profile_data.size() != sizeof(Shader::Profile) || cached_profile != profile) {
        LOG_WARNING(Render, "Pipeline cache profile changed; preserving previous shader generation");
        if (EmulatorSettings.IsPipelineCacheArchived()) {
            // Preserve the pre-existing archived-cache behavior on other targets.
            save_profile_and_schema();
            return false;
        }
        if (!db.ArchiveIncompatibleCache()) {
            LOG_ERROR(Render, "Cannot safely rotate incompatible shader cache; keeping the old files");
            return false;
        }
        if (restore_compatible_generation()) {
            return true;
        }
        save_profile_and_schema();
        return false;
    }
    if (mali_schema) {
        std::vector<u8> stored_schema{};
        db.Load(Storage::BlobType::ShaderProfile, "gow3-cache-schema", stored_schema);
        if (stored_schema.size() != sizeof(schema) ||
            std::memcmp(stored_schema.data(), schema.data(), sizeof(schema)) != 0) {
            std::printf("GOW3_MALI_SHADER_SCHEMA status=reset-old-cache meta=%u binary=%u key=%u\n",
                        schema[0], schema[1], schema[2]);
            if (!db.ArchiveIncompatibleCache()) {
                LOG_ERROR(Render, "Cannot safely rotate incompatible shader cache; keeping the old files");
                return false;
            }
            if (restore_compatible_generation()) {
                return true;
            }
            save_profile_and_schema();
            return false;
        }
    }
    return true;
}

void PipelineCache::WarmUp(const std::function<void(u32, u32)>& progress) {
    if (!CheckCacheProfile()) {
        return;
    }

    u32 num_pipelines{};
    u32 num_total_pipelines{};
    const u32 expected =
        u32(Storage::DataBase::Instance().CountBlobs(Storage::BlobType::PipelineKey));
    const auto started = std::chrono::steady_clock::now();
    const u32 warmup_threads = WarmupPool::Threads();
    std::unique_ptr<WarmupPool> pool;
    if (warmup_threads) {
        pool = std::make_unique<WarmupPool>(warmup_threads);
        warmup_pool = pool.get();
    }
    // In parallel mode the screen follows the pipelines built, not the ones read.
    const auto report = [&] {
        if (progress) {
            const u32 done = pool ? pool->built + pool->failed : num_total_pipelines;
            progress(done, std::max(expected, num_total_pipelines));
        }
    };

    Storage::DataBase::Instance().ForEachBlob(
        Storage::BlobType::PipelineKey, [&](std::vector<u8>&& data) {
            ++num_total_pipelines;
            report();

            Serialization::Archive ar{std::move(data)};
            Serialization::Reader pldata{ar};

            u32 version{};
            pldata.Read(version);
            if (version != Serialization::PipelineKeyVersion) {
                return;
            }

            u32 is_compute{};
            pldata.Read(is_compute);

            bool result{};
            if (is_compute) {
                result = LoadComputePipeline(ar);
            } else {
                result = LoadGraphicsPipeline(ar);
            }

            if (result) {
                ++num_pipelines;
            }
        });

    if (pool) {
        pool->Wait(report);
        warmup_pool = nullptr;
        // Every slot was reserved by the loaders; the ones whose build failed stay out.
        for (auto& [key, pipeline] : warmup_graphics) {
            graphics_pipelines[key] = std::move(pipeline);
        }
        for (auto& [key, pipeline] : warmup_compute) {
            compute_pipelines[key] = std::move(pipeline);
        }
        for (auto it = graphics_pipelines.begin(); it != graphics_pipelines.end();) {
            it = it->second ? std::next(it) : graphics_pipelines.erase(it);
        }
        for (auto it = compute_pipelines.begin(); it != compute_pipelines.end();) {
            it = it->second ? std::next(it) : compute_pipelines.erase(it);
        }
        num_pipelines -= pool->failed;
        warmup_graphics.clear();
        warmup_compute.clear();
        pool.reset();
    }
    std::printf("Pipeline warm-up: %u of %u pipelines in %.2f s (%u threads)\n", num_pipelines,
                num_total_pipelines,
                std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(),
                warmup_threads);
    LOG_INFO(Render, "Preloaded {} pipelines", num_pipelines);
    ReportPipelineBinaryCache();
    if (num_total_pipelines > num_pipelines) {
        LOG_WARNING(Render, "{} stale pipelines were found. Consider re-generating the cache",
                    num_total_pipelines - num_pipelines);
    }

    Storage::DataBase::Instance().FinishPreload();
}

// Inspired by PistonPort's on-demand shader index (GPL-2.0-or-later).
// Only use the existing GoW3 serialized metadata/profile. This does not replay
// title-specific raw GCN shaders, and never imports Cars 3 cache data.
bool PipelineCache::IndexMaliDiskShaders() {
    const char* opt = std::getenv("GOW3_MALI_DISK_SHADERS");
    if ((opt && opt[0] == '0') || !std::getenv("GOW3_ANDROID_PORT") ||
        instance.GetPhysicalDevice().getProperties().vendorID != 0x13B5 ||
        EmulatorSettings.IsPatchShaders() || EmulatorSettings.IsShaderCollect()) return false;
    auto& db = Storage::DataBase::Instance();
    for (const auto& name : db.ListMaliShaderBlobs()) {
        const auto sep = name.find('_');
        if (!name.starts_with("0x") || sep != 18 || name.size() <= sep + 1) continue;
        u64 hash{};
        size_t index{};
        const auto h = std::from_chars(name.data()+2, name.data()+sep, hash, 16);
        const auto i = std::from_chars(name.data()+sep+1, name.data()+name.size(), index);
        if (h.ec != std::errc{} || h.ptr != name.data()+sep ||
            i.ec != std::errc{} || i.ptr != name.data()+name.size() ||
            index >= Program::MaxPermutations) continue;
        mali_disk_permutations[hash].push_back(index);
    }
    // Base 1023daf52 has no sparse permutation support. Reject any hole rather
    // than let a default-initialized module be mistaken for a usable shader.
    for (auto it = mali_disk_permutations.begin(); it != mali_disk_permutations.end();) {
        auto& indices = it->second;
        std::ranges::sort(indices);
        bool valid = !indices.empty();
        for (size_t n = 0; n < indices.size(); ++n) valid &= indices[n] == n;
        if (!valid) it = mali_disk_permutations.erase(it);
        else ++it;
    }
    std::printf("GOW3_MALI_DISK_SHADER_INDEX programs=%zu\n", mali_disk_permutations.size());
    return !mali_disk_permutations.empty();
}

bool PipelineCache::LoadMaliDiskProgram(u64 hash, Shader::HwStage hw_stage,
                                       Shader::SwStage sw_stage) {
    const auto found = mali_disk_permutations.find(hash);
    if (found == mali_disk_permutations.end()) return false;
    auto indices = std::move(found->second);
    mali_disk_permutations.erase(found); // at most one attempt per program
    auto program = std::make_unique<Program>();
    auto device = instance.GetDevice();
    SCOPE_EXIT {
        if (program) {
            for (const auto& m : program->modules) {
                if (m.module) device.destroyShaderModule(m.module);
            }
        }
    };
    auto& db = Storage::DataBase::Instance();
    try {
        for (const size_t idx : indices) {
            Shader::Info info{};
            Shader::StageSpecialization spec{};
            std::optional<Shader::Gcn::FetchShaderData> fetch;
            size_t saved_idx{};
            std::vector<u8> meta;
            db.Load(Storage::BlobType::ShaderMeta, fmt::format("{:#018x}", HashCombine(hash, u64(idx))), meta);
            if (meta.empty() || meta.size() > 4 * 1024 * 1024) return false;
            Serialization::Archive ar{std::move(meta)};
            spec.info = &info;
            if (!LoadShaderMeta(ar, info, fetch, spec, saved_idx) || saved_idx != idx ||
                info.pgm_hash != hash || info.hw_stage != hw_stage || info.sw_stage != sw_stage)
                return false;
            std::vector<u32> spv;
            db.Load(Storage::BlobType::ShaderBinary, fmt::format("{:#018x}_{}", hash, idx), spv);
            if (spv.size() < 5 || spv.size() > 4 * 1024 * 1024 || spv[0] != 0x07230203u)
                return false;
            const auto module = CompileSPV(spv, device, true);
            if (!module) return false;
            if (idx == 0) program->info = std::move(info);
            spec.info = &program->info;
            program->AddPermut(module, std::move(spec));
        }
        program->info_template = std::make_unique<Shader::Info>(program->info);
        std::unique_lock lock{programs_mutex};
        if (program_cache.find(hash) != program_cache.end()) return false;
        program_cache.emplace(hash, std::move(program));
        return true;
    } catch (const std::exception&) {
        return false; // normal live compilation remains the fallback
    }
}

void PipelineCache::StartOnDemand() {
    if (CheckCacheProfile()) IndexMaliDiskShaders();
    Storage::DataBase::Instance().FinishPreload();
    std::printf("Pipeline startup: on demand, no bulk warm-up\n");
}

// gow3: one cached shader stage read by the background warm-up, shared by every cached
// pipeline that uses it. A pool thread fills it; the GPU thread merges it into program_cache
// once (MergeWarmStage).
struct PipelineCache::WarmStage {
    vk::Device device;
    std::unique_ptr<Program> program;
    // Immutable metadata created once per cached shader and reused by every
    // background pipeline that refers to this stage.
    std::unique_ptr<Shader::Info> compile_info;
    Shader::StageSpecialization spec{};
    std::optional<Shader::Gcn::FetchShaderData> fetch;
    size_t perm_idx{};
    vk::ShaderModule module{};
    // GPU thread, from the merge on.
    bool merged = false;
    bool module_kept = false;           ///< the module now belongs to a Program
    const Shader::Info* info = nullptr; ///< null: not usable (read failed or conflict)
    vk::ShaderModule result{};

    ~WarmStage() {
        if (module && !module_kept) {
            device.destroyShaderModule(module);
        }
    }
};

// gow3: StartBackgroundWarmUp. The pool reads the store and builds the pipelines at low
// priority; the GPU thread merges the stages and publishes the pipelines a few at a time.
struct PipelineCache::BackgroundWarmup {
    struct Entry {
        std::chrono::steady_clock::time_point queued;
        bool compute = false;
        GraphicsPipelineKey graphics_key{};
        ComputePipelineKey compute_key{};
        GraphicsPipeline::SerializationSupport sdata{};
        std::array<std::shared_ptr<WarmStage>, MaxShaderStages> stages{};
    };
    struct Built {
        GraphicsPipelineKey graphics_key{};
        ComputePipelineKey compute_key{};
        std::unique_ptr<GraphicsPipeline> graphics;
        std::unique_ptr<ComputePipeline> compute;
        // Retain stage-owned immutable shader metadata until GPU publication.
        std::array<std::shared_ptr<WarmStage>, MaxShaderStages> stage_refs{};
        std::array<const Shader::Info*, MaxShaderStages> live_infos{};
    };

    std::unordered_map<u64, std::shared_ptr<WarmStage>> stages; ///< read job only
    WarmupInbox<Entry> read;
    WarmupInbox<Built> built;
    std::atomic<u32> total{0}, done{0};
    std::atomic<bool> reading{true}, stopping{false};
    std::atomic<u64> reader_ns{0}, entry_ns{0}, shader_io_ns{0}, module_ns{0};
    std::atomic<u64> read_queue_ns{0}, build_queue_ns{0}, build_ns{0};
    std::atomic<u32> entries{0}, modules{0}, submitted{0}, completed{0};
    u64 pump_ns = 0, pump_max_ns = 0, pump_gap_max_ns = 0;
    u32 batches = 0;
    bool finished = false;
    bool mali = false; // interactive GPU thread: throttle cache publication and stage merges
    u32 loaded = 0, threads = 0;
    std::chrono::steady_clock::time_point started, last_batch;
    std::chrono::steady_clock::time_point last_pump{}, last_report{};
    vk::UniquePipelineCache mali_worker_cache; ///< never share a live VkPipelineCache with draw thread
    std::unique_ptr<WarmupPool> pool; ///< last: its jobs use the members above
};

bool PipelineCache::StartSafeMaliWarmUp(bool prepare_cached) {
    // When warmup=0 the database was never opened, so RegisterPipelineData
    // silently skipped ALL new shader/pipeline metadata. Even a large Vulkan
    // driver cache could not precompile those pipelines on the next launch.
    // A cold run opens the writer; a matching driver cache permits preloading.
    // A Vulkan pipeline-cache blob and our driver-keyed pipeline binaries are
    // independent caches. Driver blobs can be absent after a runtime update
    // while the shader metadata/SPIR-V and pipeline-binary cache are valid.
    // Never skip preloading solely because the Vulkan blob was unavailable:
    // the background worker has its own VkPipelineCache and preserves every draw.
    // CheckCacheProfile rejects stale SPIR-V after an emulator/driver change.
    const bool compatible = CheckCacheProfile();
    const bool indexed = compatible && IndexMaliDiskShaders();
    const bool has_keys = compatible &&
        Storage::DataBase::Instance().CountBlobs(Storage::BlobType::PipelineKey) != 0;
    // Shader modules and Vulkan graphics/compute pipelines are different.
    // An index of even one shader must not suppress all known pipeline keys.
    if (!has_keys && indexed) {
        Storage::DataBase::Instance().FinishPreload();
        std::printf("GOW3_MALI_PIPELINE_PREPASS status=disk-on-demand reason=no-pipeline-keys\n");
        return true;
    }
    if (!has_keys) {
        Storage::DataBase::Instance().FinishPreload();
        std::printf("GOW3_MALI_PIPELINE_PREPASS status=record-only reason=no-pipeline-keys\n");
        return true;
    }
    // Preserve the explicit on-demand override for bisecting drivers.
    const char* ondemand = std::getenv("GOW3_MALI_PIPELINE_ON_DEMAND");
    if (!prepare_cached && ondemand && ondemand[0] == '1') {
        Storage::DataBase::Instance().FinishPreload();
        return true;
    }
    if (!Storage::DataBase::Instance().ConcurrentReads() || !compatible) {
        Storage::DataBase::Instance().FinishPreload();
        std::printf("GOW3_MALI_PIPELINE_PREPASS status=record-only driver_cache=%u profile=%u\n",
                    unsigned(mali_driver_cache_restored), unsigned(compatible));
        return true;
    }
    std::printf("GOW3_MALI_PIPELINE_PREPASS status=background driver_cache=%u profile=1\n",
                unsigned(mali_driver_cache_restored));
    return StartBackgroundWarmUp();
}

// Piston-inspired preparation of known pipeline keys before the first frame.
 // The validated cache, private VkPipelineCache and original asynchronous worker
 // are reused. Never enter the old synchronous stale-cache loader on Mali.
void PipelineCache::PrepareCachedMaliPipelines(const std::function<void(u32,u32)>& progress) {
    StartSafeMaliWarmUp(true);
    if (!background) return;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(12);
    auto next_report = std::chrono::steady_clock::now();
    while (background && !background->finished &&
           std::chrono::steady_clock::now() < deadline) {
        PumpWarmUp();
        const auto now = std::chrono::steady_clock::now();
        if (progress && now >= next_report && background) {
            const u32 done = background->done + background->pool->failed;
            progress(done, std::max(background->total.load(), done));
            next_report = now + std::chrono::milliseconds(250);
        }
        if (background && !background->finished)
            std::this_thread::sleep_for(std::chrono::milliseconds(4));
    }
    // Do not join/wait for an expensive driver compile. The existing draw-side
    // pump will publish any remaining work after the loading screen ends.
    std::printf("GOW3_MALI_CACHED_PREPARE finished=%u\n",
                unsigned(!background || background->finished));
}

bool PipelineCache::StartBackgroundWarmUp() {
    if (!Storage::DataBase::Instance().ConcurrentReads()) {
        return false;
    }
    if (!CheckCacheProfile()) {
        return true; // nothing cached yet
    }
    background = new BackgroundWarmup;
    auto& warm = *background;
    warm.started = std::chrono::steady_clock::now();
    // A single low-priority worker keeps FEX and PanVK's live render thread
    // available. Desktop compilation retains its established thread count.
    const bool mali = std::getenv("GOW3_ANDROID_PORT") &&
        instance.GetPhysicalDevice().getProperties().vendorID == 0x13B5;
    warm.mali = mali;
    warm.threads = mali ? 1u
        : WarmupThreadCount(std::max(1u, std::thread::hardware_concurrency()));
    if (mali) {
        // vkCreate*Pipelines accesses VkPipelineCache; the render thread can
        // create pipelines concurrently. Give the precompiler its own handle
        // instead of sharing the render cache with unsynchronized drivers.
        auto [result, private_cache] = instance.GetDevice().createPipelineCacheUnique({});
        if (result != vk::Result::eSuccess) {
            std::printf("GOW3_MALI_PIPELINE_PREPASS status=record-only reason=private-cache-failed\n");
            delete background;
            background = nullptr;
            Storage::DataBase::Instance().FinishPreload();
            return true;
        }
        // Seed once from the already validated live cache. Creating a fresh
        // empty VkPipelineCache here discarded the restored driver work.
        SeedMaliWarmupCache(*private_cache);
        warm.mali_worker_cache = std::move(private_cache);
    }
    warm.pool = std::make_unique<WarmupPool>(warm.threads, true);
    // The first job reads the whole store; with one thread the builds queue behind it.
    warm.pool->Push([this, &warm] {
        const auto reader_started = std::chrono::steady_clock::now();
        auto& db = Storage::DataBase::Instance();
        SCOPE_EXIT {
            warm.stages.clear();
            warm.reader_ns = ElapsedNs(reader_started);
            warm.reading = false;
        };
        warm.total = u32(db.CountBlobs(Storage::BlobType::PipelineKey));
        db.ForEachBlob(
            Storage::BlobType::PipelineKey,
            [&](std::vector<u8>&& data) {
                try {
                    ReadWarmEntry(warm, std::move(data));
                } catch (const std::exception& e) {
                    warm.done.fetch_add(1, std::memory_order_relaxed);
                    LOG_WARNING(Render_Vulkan, "Skipping invalid warmup entry: {}", e.what());
                } catch (...) {
                    warm.done.fetch_add(1, std::memory_order_relaxed);
                    LOG_WARNING(Render_Vulkan, "Skipping invalid warmup entry");
                }
            },
            [&] { return warm.stopping.load(std::memory_order_relaxed); });
        return true;
    });
    std::printf("Pipeline warm-up: loading in the background (%u threads)\n", warm.threads);
    return true;
}

void PipelineCache::ReadWarmEntry(BackgroundWarmup& warm, std::vector<u8>&& data) {
    const auto entry_started = std::chrono::steady_clock::now();
    SCOPE_EXIT { warm.entry_ns += ElapsedNs(entry_started); ++warm.entries; };
    const auto skip = [&] { warm.done.fetch_add(1, std::memory_order_relaxed); };
    Serialization::Archive ar{std::move(data)};
    Serialization::Reader pldata{ar};
    u32 version{};
    pldata.Read(version);
    if (version != Serialization::PipelineKeyVersion) {
        return skip();
    }
    u32 is_compute{};
    pldata.Read(is_compute);

    BackgroundWarmup::Entry entry{};
    entry.compute = is_compute != 0;
    std::array<u64, MaxShaderStages> hashes{};
    if (entry.compute) {
        entry.compute_key.Deserialize(ar);
        ComputePipeline::SerializationSupport sdata{};
        sdata.Deserialize(ar);
        hashes[0] = entry.compute_key.value;
    } else {
        entry.graphics_key.Deserialize(ar);
        entry.sdata.Deserialize(ar);
        for (u32 i = 0; i < MaxShaderStages; ++i) {
            hashes[i] = entry.graphics_key.stage_hashes[i];
        }
    }

    auto& db = Storage::DataBase::Instance();
    for (u32 i = 0; i < MaxShaderStages; ++i) {
        if (!hashes[i]) {
            continue;
        }
        auto& stage = warm.stages[hashes[i]];
        if (!stage) {
            stage = std::make_shared<WarmStage>();
            stage->device = instance.GetDevice();
            stage->program = std::make_unique<Program>();
            stage->spec.info = &stage->program->info;
            const auto io_started = std::chrono::steady_clock::now();
            u64 module_time = 0;
            std::vector<u8> meta_blob;
            db.Load(Storage::BlobType::ShaderMeta, fmt::format("{:#018x}", hashes[i]), meta_blob);
            if (!meta_blob.empty()) {
                Serialization::Archive meta_ar{std::move(meta_blob)};
                if (LoadShaderMeta(meta_ar, stage->program->info, stage->fetch, stage->spec,
                                   stage->perm_idx)) {
                    stage->compile_info = std::make_unique<Shader::Info>(stage->program->info);
                    stage->compile_info->user_data = {};
                    std::vector<u32> spv;
                    db.Load(Storage::BlobType::ShaderBinary,
                            fmt::format("{:#018x}_{}", stage->program->info.pgm_hash,
                                        stage->perm_idx),
                            spv);
                    if (!spv.empty()) {
                        const auto module_started = std::chrono::steady_clock::now();
                        stage->module = CompileSPV(spv, stage->device);
                        module_time = ElapsedNs(module_started);
                        warm.module_ns += module_time;
                        ++warm.modules;
                    }
                }
            }
            warm.shader_io_ns += ElapsedNs(io_started) - module_time;
            if (!stage->module) {
                stage->merged = true; // unusable: info stays null
            }
        }
        entry.stages[i] = stage;
    }
    entry.queued = std::chrono::steady_clock::now();
    warm.read.Push(std::move(entry));
}

bool PipelineCache::MergeWarmStage(WarmStage& stage) {
    stage.merged = true;
    // Cached permutation indexes must never force an unbounded vector resize.
    if (!stage.program || !stage.module || stage.perm_idx >= Program::MaxPermutations) {
        return false;
    }
    const u64 hash = stage.program->info.pgm_hash;
    const auto it_pgm = program_cache.find(hash);
    if (it_pgm == program_cache.end()) {
        Program* program = stage.program.get();
        program->InsertPermut(stage.module, std::move(stage.spec), stage.perm_idx);
        program_cache.emplace(hash, std::move(stage.program));
        stage.module_kept = true;
        stage.result = stage.module;
        stage.info = &program->info;
        return true;
    }
    // The game already uses this shader: its permutations are the ones that count.
    Program& program = *it_pgm->second;
    if (program.pending) {
        return false; // the game is compiling a permutation that takes the next index
    }
    const auto it = std::ranges::find(program.modules, stage.spec, &Program::Module::spec);
    if (it != program.modules.end()) {
        if (size_t(std::distance(program.modules.begin(), it)) != stage.perm_idx) {
            return false;
        }
        stage.result = it->module;
    } else {
        if (stage.perm_idx < program.modules.size() && program.modules[stage.perm_idx].module) {
            return false;
        }
        stage.spec.info = &program.info;
        program.InsertPermut(stage.module, std::move(stage.spec), stage.perm_idx);
        stage.module_kept = true;
        stage.result = stage.module;
    }
    stage.info = &program.info;
    return true;
}

void PipelineCache::PumpWarmUp(bool publish_ready_now) {
    if (!background || background->finished) {
        return;
    }
    auto& warm = *background;
    using namespace std::chrono_literals;
    const auto pump_started = std::chrono::steady_clock::now();
    // A draw calls PumpWarmUp on every pipeline lookup. The former path
    // acquired the built-queue mutex every draw and could publish 64
    // pipelines in a single draw, competing with the PM4 thread.
    // Mali batches both ready publications and stage merges every 4 ms.
    // Desktop retains its previous eager pipeline publication behavior.
    if (warm.mali && pump_started - warm.last_batch < 4ms && !publish_ready_now) {
        return;
    }
    if (warm.last_pump.time_since_epoch().count()) {
        warm.pump_gap_max_ns = std::max(warm.pump_gap_max_ns,
            u64(std::chrono::duration_cast<std::chrono::nanoseconds>(
                    pump_started - warm.last_pump).count()));
    }
    warm.last_pump = pump_started;
    SCOPE_EXIT {
        const auto ns = ElapsedNs(pump_started);
        warm.pump_ns += ns;
        warm.pump_max_ns = std::max(warm.pump_max_ns, ns);
    };

    // Built pipelines: the first one ready for a key wins (the game may have compiled it).
    for (auto& built : warm.built.Take(warm.mali ? 8 : 64)) {
        // The worker owns private Shader::Info snapshots. Publish only after
        // restoring stable live stage pointers.
        if (built.graphics) {
            built.graphics->PublishStages(built.live_infos);
        } else if (built.compute) {
            built.compute->PublishStage(built.live_infos[0]);
        }
        const bool kept =
            built.graphics
                ? PublishFirst(graphics_pipelines, built.graphics_key, std::move(built.graphics))
                : PublishFirst(compute_pipelines, built.compute_key, std::move(built.compute));
        warm.loaded += kept;
        warm.done.fetch_add(1, std::memory_order_relaxed);
    }

    if (publish_ready_now) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - warm.last_batch < 4ms) {
        return;
    }
    warm.last_batch = now;
    ++warm.batches;
    const u32 done = warm.done + warm.pool->failed;
    Gow3Overlay::SetBackgroundLoading(done, std::max(warm.total.load(), done));

    static const std::array<Shader::RuntimeInfo, MaxShaderStages> no_runtime_infos{};
    // Limit the GPU thread's serialized shader metadata merging to eight
    // entries per Mali batch. Work remains queued; it is not discarded.
    for (auto& entry : warm.read.Take(warm.mali ? 8 : 32)) {
        warm.read_queue_ns += ElapsedNs(entry.queued);
        if (entry.compute ? compute_pipelines.contains(entry.compute_key)
                          : graphics_pipelines.contains(entry.graphics_key)) {
            warm.done.fetch_add(1, std::memory_order_relaxed); // the game compiled it first
            continue;
        }
        std::array<const Shader::Info*, MaxShaderStages> infos{};
        std::array<vk::ShaderModule, MaxShaderStages> modules{};
        std::optional<Shader::Gcn::FetchShaderData> fetch;
        bool usable = true;
        {
            std::unique_lock lock{programs_mutex};
            for (u32 i = 0; i < MaxShaderStages && usable; ++i) {
                if (!entry.stages[i]) {
                    continue;
                }
                auto& stage = *entry.stages[i];
                if (!stage.merged) {
                    MergeWarmStage(stage);
                }
                usable = stage.info != nullptr;
                infos[i] = stage.info;
                modules[i] = stage.result;
                fetch = stage.fetch; // the blocking load keeps the last stage's too
            }
        }
        // Background warmup uses serialized metadata too, not live guest SHARPs.
        // Both compute and graphics must skip dynamic-mip layouts here.
        if (usable && entry.compute && (!infos[0] || !modules[0])) {
            usable = false;
        }
        if (usable && !entry.compute &&
            std::ranges::none_of(modules, [](vk::ShaderModule module) { return bool(module); })) {
            usable = false;
        }
        if (usable && std::ranges::any_of(infos, NeedsLiveImageSharpForLayout)) {
            usable = false;
        }
        if (!usable) {
            warm.done.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        // Program::info is rewritten every draw. Cache one read-only copy per
        // shader, not one expensive copy per pipeline, and retain each stage
        // through the asynchronous build and its publication.
        const auto stage_refs = entry.stages;
        std::array<const Shader::Info*, MaxShaderStages> build_infos{};
        for (u32 i = 0; i < MaxShaderStages; ++i) {
            if (!infos[i]) {
                continue;
            }
            if (!stage_refs[i] || !stage_refs[i]->compile_info) {
                usable = false;
                break;
            }
            build_infos[i] = stage_refs[i]->compile_info.get();
        }
        if (!usable) {
            warm.done.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        ++warm.submitted;
        warm.pool->Push([this, &warm, queued = std::chrono::steady_clock::now(),
                          compute = entry.compute, graphics_key = entry.graphics_key,
                          compute_key = entry.compute_key, sdata = entry.sdata,
                          live_infos = infos, build_infos, stage_refs, modules,
                          fetch]() mutable {
            const auto build_started = std::chrono::steady_clock::now();
            warm.build_queue_ns += ElapsedNs(queued);
            SCOPE_EXIT { warm.build_ns += ElapsedNs(build_started); ++warm.completed; };
            BackgroundWarmup::Built built{graphics_key, compute_key};
            built.stage_refs = stage_refs;
            built.live_infos = live_infos;
            if (compute) {
                ComputePipeline::SerializationSupport compute_data{};
                built.compute = std::make_unique<ComputePipeline>(
                    instance, scheduler, desc_heap, profile,
                    warm.mali_worker_cache ? *warm.mali_worker_cache : *pipeline_cache,
                    compute_key, *build_infos[0], modules[0], compute_data, true);
            } else {
                built.graphics = std::make_unique<GraphicsPipeline>(
                    instance, scheduler, desc_heap, profile, graphics_key,
                    warm.mali_worker_cache ? *warm.mali_worker_cache : *pipeline_cache, build_infos,
                    no_runtime_infos, fetch, modules, sdata, true);
            }
            warm.built.Push(std::move(built));
            return true;
        });
    }

    if (now - warm.last_report >= 1s) {
        warm.last_report = now;
        std::printf("Warm-up progress: %.2f s, read %u, submitted %u, completed %u, done %u/%u, "
                    "batches %u, reading %u\n",
                    std::chrono::duration<double>(now - warm.started).count(),
                    warm.entries.load(), warm.submitted.load(), warm.completed.load(),
                    warm.done.load(), warm.total.load(), warm.batches, unsigned(warm.reading.load()));
    }

    if (warm.reading || !warm.read.Empty() || !warm.pool->Idle() || !warm.built.Empty()) {
        return;
    }
    // Worker queue is idle and all Vulkan creations completed; merge on the
    // GPU thread so the saved driver cache also contains warmed pipelines.
    if (warm.mali_worker_cache) {
        MergeMaliWarmupCache(*warm.mali_worker_cache);
    }
    std::printf("Pipeline warm-up: %u of %u pipelines in %.2f s in the background (%u threads)\n",
                warm.loaded, warm.total.load(),
                std::chrono::duration<double>(now - warm.started).count(), warm.threads);
    LOG_INFO(Render, "Preloaded {} pipelines in the background", warm.loaded);
    ReportPipelineBinaryCache();
    std::printf("Warm-up profile: reader wall %.3f s, entries %.3f s, shader IO/meta %.3f s, "
                "modules %.3f s (%u); GPU pump %.3f s, max %.3f ms, gap max %.3f ms, "
                "batches %u; builds %.3f thread-s, read queue %.3f item-s, "
                "build queue %.3f item-s\n",
                warm.reader_ns.load() / 1e9, warm.entry_ns.load() / 1e9,
                warm.shader_io_ns.load() / 1e9, warm.module_ns.load() / 1e9, warm.modules.load(),
                warm.pump_ns / 1e9, warm.pump_max_ns / 1e6, warm.pump_gap_max_ns / 1e6,
                warm.batches, warm.build_ns.load() / 1e9, warm.read_queue_ns.load() / 1e9,
                warm.build_queue_ns.load() / 1e9);
    std::printf("Pipeline binary profile: keys %.3f thread-s, disk/decode/migration %.3f thread-s, "
                "binary handles %.3f thread-s, driver restore %.3f thread-s, "
                "driver compile %.3f thread-s\n",
                binary_key_ns.load() / 1e9, binary_load_ns.load() / 1e9,
                binary_handles_ns.load() / 1e9, binary_restore_ns.load() / 1e9,
                binary_compile_ns.load() / 1e9);
    extern std::atomic<u64> g_gow3_pipeline_total_ns, g_gow3_pipeline_driver_ns;
    extern std::atomic<u32> g_gow3_pipelines_built;
    const u32 built = std::max(1u, g_gow3_pipelines_built.load());
    std::printf("Pipeline build time: %u graphics pipelines, %.1f ms each (driver %.1f ms, the rest "
                "%.1f ms), %.1f s in all\n",
                built, g_gow3_pipeline_total_ns / 1e6 / built, g_gow3_pipeline_driver_ns / 1e6 / built,
                (g_gow3_pipeline_total_ns - g_gow3_pipeline_driver_ns) / 1e6 / built,
                g_gow3_pipeline_total_ns / 1e9);
    // The idle threads stay parked (StopWarmUp).
    warm.finished = true;
    Gow3Overlay::SetBackgroundLoading(0, 0);
    Storage::DataBase::Instance().FinishPreload();
}

void PipelineCache::StopWarmUp() {
    if (!background) {
        return;
    }
    background->stopping = true;
    background->pool->Drain();
    if (background->mali) {
        // Save completed driver work even if the user exits before the live
        // pump finishes publishing the warmup queue. The worker is now idle.
        if (!background->finished && background->mali_worker_cache) {
            MergeMaliWarmupCache(*background->mali_worker_cache);
        }
        delete background;
    }
    // The desktop path keeps its existing shutdown behavior: joining parked
    // warmup threads has crashed in RtlWakeAllConditionVariable on Windows.
    background = nullptr;
    Gow3Overlay::SetBackgroundLoading(0, 0);
}

void PipelineCache::Sync() {
    StopDriverCache();
    StopWarmUp();
    FinishCompilations();
    SaveDriverCache();
    Storage::DataBase::Instance().Close();
}

} // namespace Vulkan

namespace Shader {

void Info::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer info{ar};

    // Never memcpy InfoPersistent as a whole: images/samplers are Boost
    // small_vectors, containing process-local heap/inline-storage pointers.
    // The former raw format deserialized stale pointers and crashed when
    // ReadWarmEntry copied the ImageResource list on a subsequent launch.
    static_assert(std::is_trivially_copyable_v<BufferResource>);
    static_assert(std::is_trivially_copyable_v<ImageResource>);
    static_assert(std::is_trivially_copyable_v<SamplerResource>);
    static_assert(std::is_trivially_copyable_v<FMaskResource>);
    info.Write(buffers);
    info.Write(images);
    info.Write(samplers);
    info.Write(fmasks);
    info.Write(ud_mask);
    info.Write(fetch_shader_sgpr_base);
    info.Write(shared_memory_scratch_size);
    info.Write(pgm_hash);
    info.Write(tess_consts_dword_offset);
    info.Write(tess_consts_ptr_base);
    info.Write(hw_stage);
    info.Write(sw_stage);
    info.Write(mrt_mask);
    info.Write(has_fetch_shader);
    info.Write(has_bitwise_xor);
    info.Write(uses_dma);
    info.Write(flattened_ud_buf);
    srt_info.Serialize(ar);
}

bool Info::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader info{ar};
    const auto read_field = [&](auto& value) -> bool {
        if (!ar.CanRead(sizeof(value))) {
            return false;
        }
        info.Read(value);
        return true;
    };
    const auto read_list = [&](auto& list, size_t max_count) -> bool {
        using Item = typename std::decay_t<decltype(list)>::value_type;
        static_assert(std::is_trivially_copyable_v<Item>);
        size_t count{};
        if (!read_field(count) || count > max_count ||
            !ar.CanRead(count * sizeof(Item))) {
            return false;
        }
        list.clear();
        for (size_t i = 0; i < count; ++i) {
            Item element{};
            info.Read(element);
            list.push_back(std::move(element));
        }
        return true;
    };
    // Limit cached resource counts even for small_vector (which can grow
    // beyond inline capacity). Reject malformed caches instead of crashing.
    if (!read_list(buffers, NUM_BUFFERS) ||
        !read_list(images, NUM_IMAGES * 4) ||
        !read_list(samplers, NUM_SAMPLERS * 4) ||
        !read_list(fmasks, NUM_FMASKS)) {
        return false;
    }
    if (!read_field(ud_mask) ||
        !read_field(fetch_shader_sgpr_base) ||
        !read_field(shared_memory_scratch_size) ||
        !read_field(pgm_hash) ||
        !read_field(tess_consts_dword_offset) ||
        !read_field(tess_consts_ptr_base) ||
        !read_field(hw_stage) ||
        !read_field(sw_stage) ||
        !read_field(mrt_mask) ||
        !read_field(has_fetch_shader) ||
        !read_field(has_bitwise_xor) ||
        !read_field(uses_dma)) {
        return false;
    }
    size_t flat_size{};
    if (!read_field(flat_size) || flat_size > (1u << 16) ||
        !ar.CanRead(flat_size * sizeof(u32))) {
        return false;
    }
    flattened_ud_buf.resize(flat_size);
    if (flat_size) {
        info.Read(flattened_ud_buf.data(), flat_size * sizeof(u32));
    }
    return srt_info.Deserialize(ar);
}

void Gcn::FetchShaderData::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer fetch{ar};
    ar.Grow(6 + attributes.size() * sizeof(VertexAttribute));

    fetch.Write(size);
    fetch.Write(vertex_offset_sgpr);
    fetch.Write(instance_offset_sgpr);
    fetch.Write(attributes);
}

bool Gcn::FetchShaderData::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader fetch{ar};

    fetch.Read(size);
    fetch.Read(vertex_offset_sgpr);
    fetch.Read(instance_offset_sgpr);
    fetch.Read(attributes);

    return true;
}

void PersistentSrtInfo::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer srt{ar};

    const auto* code = static_cast<const u8*>(SrtWalkerCode(walker_func));
    if (walker_func_size && !code) {
        PersistentSrtInfo copy = *this;
        copy.walker_func = {};
        copy.walker_func_size = 0;
        srt.Write(&copy, sizeof(copy));
        return;
    }
    srt.Write(this, sizeof(*this));
    if (walker_func_size) {
        srt.Write(code, walker_func_size);
    }
}

bool PersistentSrtInfo::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader srt{ar};

    if (!ar.CanRead(sizeof(*this))) {
        return false;
    }
    srt.Read(this, sizeof(*this));
    // The stored function/object belonged to the process that wrote the cache.
    walker_func = {};

    if (walker_func_size) {
        if (walker_func_size > (1u << 20) || !ar.CanRead(walker_func_size)) {
            walker_func_size = 0;
            return false;
        }
        const auto code = ar.CurrPtr();
        ar.Advance(walker_func_size);
        walker_func = RegisterWalkerCode(code, walker_func_size);
        if (!walker_func) {
            walker_func_size = 0;
            return false;
        }
    }

    return true;
}

void StageSpecialization::Serialize(Serialization::Archive& ar) const {
    Serialization::Writer spec{ar};

    spec.Write(start);
    spec.Write(runtime_info);

    spec.Write(bitset.to_string());

    if (fetch_shader_data) {
        spec.Write(sizeof(*fetch_shader_data));
        fetch_shader_data->Serialize(ar);
    } else {
        spec.Write(size_t{0});
    }

    spec.Write(vs_attribs);
    spec.Write(buffers);
    spec.Write(images);
    spec.Write(fmasks);
    spec.Write(samplers);
}

bool StageSpecialization::Deserialize(Serialization::Archive& ar) {
    Serialization::Reader spec{ar};

    spec.Read(start);
    spec.Read(runtime_info);

    std::string bits{};
    spec.Read(bits);
    bitset = std::bitset<MaxStageResources>(bits);

    u64 fetch_data_size{};
    spec.Read(fetch_data_size);

    if (fetch_data_size) {
        Gcn::FetchShaderData fetch_data;
        fetch_data.Deserialize(ar);
        fetch_shader_data = fetch_data;
    }

    spec.Read(vs_attribs);
    spec.Read(buffers);
    spec.Read(images);
    spec.Read(fmasks);
    spec.Read(samplers);

    return true;
}

} // namespace Shader
