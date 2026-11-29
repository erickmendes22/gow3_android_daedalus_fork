// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <vector>
#include <cstdio>
#include <set>
#include <tuple>
#include <mutex>
#include <unordered_map>
#include "common/assert.h"
#include "video_core/renderer_vulkan/vk_shader_util.h"
#include "video_core/renderer_vulkan/ub2_qcom_gpu_policy.h"
#include "video_core/renderer_vulkan/ub2_shader_cost.h"

namespace Vulkan {
namespace {
// Only shader creation and pipeline creation touch this map, never draws.
// Reused handles are overwritten even for non-fragment modules.
std::mutex ub2_shader_mutex;
struct Ub2ShaderProperties {
    Ub2Vrs::FragmentClass fragment_class;
    bool color_exports_only;
    bool independent_wave;
    Ub2ShaderCost::Summary cost;
};
std::unordered_map<VkShaderModule, Ub2ShaderProperties> ub2_shader_classes;
// Deduplicate actual SPIR-V variants, not just the guest shader hash.
std::set<std::tuple<u64,u64,u32>> ub2_shader_reported;
std::mutex ub2_dump_mutex;
std::set<u64> ub2_dumped;
u64 ub2_dump_bytes=0, ub2_dump_failures=0;
constexpr u64 Ub2DumpLimit=64ull*1024*1024;

void DumpUb2Spirv(std::span<const u32> words, u64 digest) {
    const char* dir=std::getenv("GOW3_UB2_SHADER_DIR");
    if (!dir || !*dir) return;
    std::scoped_lock lock{ub2_dump_mutex};
    if (ub2_dumped.contains(digest)) return;
    const auto bytes=words.size_bytes();
    if (bytes>Ub2DumpLimit-ub2_dump_bytes) {
        if (ub2_dump_failures++==0)
            std::printf("UB2_SHADER_EXPORT incomplete=budget limit=%llu\n",
                        static_cast<unsigned long long>(Ub2DumpLimit));
        return;
    }
    char name[32];
    std::snprintf(name,sizeof(name),"%016llx.spv",static_cast<unsigned long long>(digest));
    const auto target=std::filesystem::path(dir)/name;
    auto temp=target;
    temp += ".tmp";
    std::error_code ec;
    std::filesystem::create_directories(target.parent_path(),ec);
    if (!ec) {
        std::ofstream stream(temp,std::ios::binary|std::ios::trunc);
        if (stream) {
            stream.write(reinterpret_cast<const char*>(words.data()),
                         static_cast<std::streamsize>(bytes));
            stream.close();
            if (stream) std::filesystem::rename(temp,target,ec);
            else ec=std::make_error_code(std::errc::io_error);
        } else ec=std::make_error_code(std::errc::io_error);
    }
    if (ec) {
        std::error_code ignored;
        std::filesystem::remove(temp,ignored);
        ++ub2_dump_failures;
        std::printf("UB2_SHADER_EXPORT digest=%016llx status=io_error code=%d failures=%llu\n",
            static_cast<unsigned long long>(digest),ec.value(),
            static_cast<unsigned long long>(ub2_dump_failures));
        return;
    }
    ub2_dumped.insert(digest);
    ub2_dump_bytes+=bytes;
    std::printf("UB2_SHADER_EXPORT digest=%016llx bytes=%zu total_files=%zu total_bytes=%llu status=ok\n",
        static_cast<unsigned long long>(digest),bytes,ub2_dumped.size(),
        static_cast<unsigned long long>(ub2_dump_bytes));
}
}
Ub2Vrs::FragmentClass GetUb2VrsFragmentClass(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it = ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it == ub2_shader_classes.end() ? Ub2Vrs::FragmentClass::Unknown : it->second.fragment_class;
}
bool IsUb2ColorExportsOnly(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it = ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it != ub2_shader_classes.end() && it->second.color_exports_only;
}

bool IsUb2IndependentGraphicsWave(vk::ShaderModule module) {
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it!=ub2_shader_classes.end() && it->second.independent_wave;
}

u64 GetUb2ShaderDigest(vk::ShaderModule module) {
    if (!module) return 0;
    std::scoped_lock lock{ub2_shader_mutex};
    const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
    return it!=ub2_shader_classes.end() && it->second.cost.valid ? it->second.cost.digest : 0;
}

void ReportUb2ShaderCost(vk::ShaderModule module, u64 guest_hash, u32 stage) {
    if (!module) return;
    Ub2ShaderProperties properties{};
    {
        std::scoped_lock lock{ub2_shader_mutex};
        const auto it=ub2_shader_classes.find(static_cast<VkShaderModule>(module));
        if (it==ub2_shader_classes.end() || !it->second.cost.valid) return;
        properties=it->second;
        if (!ub2_shader_reported.emplace(guest_hash,properties.cost.digest,stage).second) return;
    }
    const auto& c=properties.cost;
    std::printf("UB2_SHADER_COST guest=%016llx spirv=%016llx stage=%u words=%u instructions=%u loads=%u stores=%u access_chains=%u image_ops=%u sampling=%u arithmetic=%u ext_inst=%u branches=%u loops=%u calls=%u derivatives=%u atomics=%u kills=%u subgroup=%u early_tests=%u depth_replace=%u pure_color=%u fragment_class=%u\n",
        static_cast<unsigned long long>(guest_hash),static_cast<unsigned long long>(c.digest),stage,
        c.words,c.instructions,c.loads,c.stores,c.access_chains,c.image_ops,c.sampling,c.arithmetic,
        c.ext_inst,c.branches,c.loops,c.calls,c.derivatives,c.atomics,c.kills,c.subgroup,
        c.early_tests,c.depth_replace,unsigned(properties.color_exports_only),unsigned(properties.fragment_class));
}

void ReportUb2DriverStats(vk::Device device, const vk::GraphicsPipelineCreateInfo& info,
                          u64 pipeline_id, u64 vs, u64 ps, bool coarse) {
#ifdef __ANDROID__
    const bool hot=ps==0x107d87f9d56574cfull || ps==0x782d705bc1c01219ull ||
        ps==0xd5294e78f998dd83ull || vs==0xd0b03eebc03ffde3ull ||
        ps==0xd0b03eebc03ffde3ull || vs==0xd5294e78f998dd83ull;
    if (!hot) return;
    static std::mutex mutex;
    static std::set<std::pair<u64,bool>> attempted;
    {
        std::scoped_lock lock{mutex};
        if (attempted.size()>=24 || !attempted.emplace(pipeline_id,coarse).second) return;
    }
    const auto& d=VULKAN_HPP_DEFAULT_DISPATCHER;
    if (!d.vkGetPipelineExecutablePropertiesKHR || !d.vkGetPipelineExecutableStatisticsKHR) return;
    // Separate disposable pipeline: no production flags, shader or cache change.
    auto probe=info;
    probe.flags |= vk::PipelineCreateFlagBits::eCaptureStatisticsKHR;
    auto result=device.createGraphicsPipelineUnique({},probe);
    if (result.result!=vk::Result::eSuccess || !result.value) {
        std::printf("UB2_DRIVER_STATS pipeline=%016llx coarse=%u status=create_failed result=%d\n",
            static_cast<unsigned long long>(pipeline_id),unsigned(coarse),int(result.result));
        return;
    }
    const VkDevice dev=static_cast<VkDevice>(device);
    VkPipelineInfoKHR pi{};
    pi.sType=VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR;
    pi.pipeline=static_cast<VkPipeline>(*result.value);
    u32 count=0;
    VkResult status=d.vkGetPipelineExecutablePropertiesKHR(dev,&pi,&count,nullptr);
    if (status!=VK_SUCCESS || !count || count>64) {
        std::printf("UB2_DRIVER_STATS pipeline=%016llx coarse=%u status=properties_unavailable result=%d count=%u\n",
            static_cast<unsigned long long>(pipeline_id),unsigned(coarse),int(status),count);
        return;
    }
    std::vector<VkPipelineExecutablePropertiesKHR> props(count);
    for (auto& p:props) p.sType=VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR;
    status=d.vkGetPipelineExecutablePropertiesKHR(dev,&pi,&count,props.data());
    if (status!=VK_SUCCESS || count>props.size()) return;
    std::printf("UB2_DRIVER_STATS pipeline=%016llx coarse=%u status=ok executables=%u\n",
        static_cast<unsigned long long>(pipeline_id),unsigned(coarse),count);
    for (u32 i=0;i<count;++i) {
        const auto& p=props[i];
        std::printf("UB2_DRIVER_EXECUTABLE pipeline=%016llx coarse=%u index=%u stages=%x subgroup=%u name=\"%.256s\"\n",
            static_cast<unsigned long long>(pipeline_id),unsigned(coarse),i,
            unsigned(p.stages),p.subgroupSize,p.name);
        VkPipelineExecutableInfoKHR ei{};
        ei.sType=VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR;
        ei.pipeline=pi.pipeline;
        ei.executableIndex=i;
        u32 n=0;
        status=d.vkGetPipelineExecutableStatisticsKHR(dev,&ei,&n,nullptr);
        if (status!=VK_SUCCESS || n>1024 || !n) {
            std::printf("UB2_DRIVER_STATS pipeline=%016llx coarse=%u index=%u status=stats_unavailable result=%d count=%u\n",
                static_cast<unsigned long long>(pipeline_id),unsigned(coarse),i,int(status),n);
            continue;
        }
        std::vector<VkPipelineExecutableStatisticKHR> stats(n);
        for(auto& a:stats) a.sType=VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR;
        status=d.vkGetPipelineExecutableStatisticsKHR(dev,&ei,&n,stats.data());
        if(status!=VK_SUCCESS || n>stats.size()) continue;
        for(u32 j=0;j<n;++j) {
            const auto& a=stats[j];
            char value[96]{};
            switch(a.format) {
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR:
                std::snprintf(value,sizeof(value),"%u",a.value.b32); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR:
                std::snprintf(value,sizeof(value),"%lld",static_cast<long long>(a.value.i64)); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR:
                std::snprintf(value,sizeof(value),"%llu",static_cast<unsigned long long>(a.value.u64)); break;
            case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR:
                std::snprintf(value,sizeof(value),"%.17g",a.value.f64); break;
            default: std::snprintf(value,sizeof(value),"unknown"); break;
            }
            std::printf("UB2_DRIVER_STAT pipeline=%016llx coarse=%u index=%u format=%u name=\"%.256s\" value=%s\n",
                static_cast<unsigned long long>(pipeline_id),unsigned(coarse),i,unsigned(a.format),a.name,value);
        }
    }
#else
    (void)device; (void)info; (void)pipeline_id; (void)vs; (void)ps; (void)coarse;
#endif
}

vk::ShaderModule CompileSPV(std::span<const u32> code, vk::Device device) {
    const vk::ShaderModuleCreateInfo shader_info = {
        .codeSize = code.size() * sizeof(u32),
        .pCode = code.data(),
    };

    auto [module_result, module] = device.createShaderModule(shader_info);
    ASSERT_MSG(module_result == vk::Result::eSuccess, "Failed to compile SPIR-V shader: {}",
               vk::to_string(module_result));
#ifdef __ANDROID__
    static const bool classify = std::getenv("BB_AOT") != nullptr;
    if (classify && module) {
        const auto type = Ub2Vrs::Classify(code);
        const bool color_exports_only = (type == Ub2Vrs::FragmentClass::Color ||
            type == Ub2Vrs::FragmentClass::Position) && Ub2QcomGpu::ColorExportsOnly(code);
        const bool independent_wave=color_exports_only ||
            (type==Ub2Vrs::FragmentClass::Unknown && Ub2QcomGpu::IndependentGraphicsWave(code));
        const auto cost=Ub2ShaderCost::Analyze(code);
        if (cost.valid) DumpUb2Spirv(code,cost.digest);
        std::scoped_lock lock{ub2_shader_mutex};
        ub2_shader_classes.insert_or_assign(static_cast<VkShaderModule>(module),
            Ub2ShaderProperties{type, color_exports_only, independent_wave, cost});
    }
#endif
    return module;
}

} // namespace Vulkan
