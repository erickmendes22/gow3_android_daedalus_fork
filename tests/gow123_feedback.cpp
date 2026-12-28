// Compile with -std=c++20, Vulkan-Headers and the renderer_vulkan include path.
#include "gow123_feedback.h"
#define VULKAN_HPP_NO_EXCEPTIONS
#define VULKAN_HPP_NO_CONSTRUCTORS
#include <vulkan/vulkan.hpp>
#include <cassert>
#include <algorithm>
#include <vector>
#include "driver_cache_file.h"

template<class Info>
void typecheck(vk::Device device, vk::PipelineCache cache, const Info& ci) {
    auto result = Gow123::CreatePipeline(ci,"typecheck",[&](const auto& info) {
        if constexpr (std::is_same_v<Info,vk::ComputePipelineCreateInfo>)
            return device.createComputePipelineUnique(cache,info);
        else return device.createGraphicsPipelineUnique(cache,info);
    });
}
template void typecheck(vk::Device,vk::PipelineCache,const vk::ComputePipelineCreateInfo&);
template void typecheck(vk::Device,vk::PipelineCache,const vk::GraphicsPipelineCreateInfo&);

int main() {
    using namespace Gow123;
    assert(Restore() && Mark("booting"));
    int tag{};
    vk::GraphicsPipelineCreateInfo info{.pNext=&tag};
    struct Result {int result;};
    for (int i=0;i<4;++i) {
        auto answer = CreatePipeline(info,"graphics",[&](auto& ci){
            auto* ext=static_cast<const VkPipelineCreationFeedbackCreateInfo*>(ci.pNext);
            assert(ext->sType==VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO);
            assert(ext->pNext==&tag);
            ext->pPipelineCreationFeedback->flags=i==0?3:i==1?1:0;
            return Result{i==3?-1:0};
        });
        assert((answer.result==0)==(i!=3) && info.pNext==&tag);
    }
    assert(requests==4 && hits==1 && failed==1 && unknown==1);
    restored=true;
    Warm(3,3);
    assert(!std::filesystem::exists(std::filesystem::path(Root())/"booting"));
    Warm(2,3);
    assert(std::filesystem::exists(std::filesystem::path(Root())/"failed"));
    using namespace Vulkan::DriverCacheFile;
    Identity id{1,2,3};
    std::vector<uint8_t> bytes(4096);
    bytes[0]=32;bytes[4]=1;bytes[8]=1;bytes[12]=2;
    auto f=std::filesystem::path(Root())/"0.bin";
    assert(Save(f,bytes,id) && Load(f,id)==bytes);
    id.uuid[0]=1;
    assert(Load(f,id).empty());
    auto raw=Encode(bytes,Identity{1,2,3});
    raw.back()^=1;
    assert(Decode(raw,Identity{1,2,3}).empty());
}
