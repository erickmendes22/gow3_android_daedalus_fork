#pragma once
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace Gow113 {
struct Patch {
    uint64_t signature;
    size_t words, bound, begin, tail;
    const uint32_t* data;
    size_t length, mode;
};
#include "gow113_data.inc"

#ifdef GOW113_READY
inline VKAPI_ATTR VkResult VKAPI_CALL Module(VkDevice device, const VkShaderModuleCreateInfo* info,
                                            const VkAllocationCallbacks* alloc, VkShaderModule* out) {
    auto create = reinterpret_cast<PFN_vkCreateShaderModule>(
        VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr(device,"vkCreateShaderModule"));
    if (!create) return VK_ERROR_INITIALIZATION_FAILED;
    const auto n = info->codeSize / sizeof(uint32_t);
    const auto* words = info->pCode;
    uint64_t hash = 14695981039346656037ULL;
    for (size_t i=0; i<n; ++i) hash = (hash ^ words[i])*1099511628211ULL;
    for (const auto& p : patches) {
        if (n != p.words || hash != p.signature || info->codeSize != n*4) continue;
        if (p.mode == 5) {
            if (std::getenv("GOW115_EXPERIMENTAL_FSR")) continue;
            if (std::getenv("GOW113_NO_ACCUM") || std::getenv("GOW126_NO_AXIS")) break;
        } else if (p.mode == 4) {
            if (std::getenv("GOW117_NO_PYRAMID")) break;
        } else {
            // R114 history and preparation are opt-in for isolated comparisons.
            if (!std::getenv("GOW115_EXPERIMENTAL_FSR") ||
                std::getenv(p.mode == 3 ? "GOW113_NO_PREP" : "GOW113_NO_ACCUM")) break;
        }
        std::vector<uint32_t> buf;
        buf.reserve(p.begin+p.length+p.tail);
        buf.insert(buf.end(), words, words+p.begin);
        buf[3] = static_cast<uint32_t>(p.bound);
        buf.insert(buf.end(), p.data, p.data+p.length);
        buf.insert(buf.end(), words+n-p.tail, words+n);
        auto ci = *info;
        ci.pCode = buf.data();
        ci.codeSize = buf.size()*sizeof(uint32_t);
        const auto result = create(device,&ci,alloc,out);
        std::fprintf(stderr,"GOW113 FSR module=%s result=%d\n",
                     p.mode==5 ? "axis-clamp" : p.mode==4 ? "pyramid-merge5" : p.mode==3 ? "prep9" : p.mode==1 ? "history-lut" : "history-sinc",int(result));
        if (p.mode == 5 && result != VK_SUCCESS && result != VK_ERROR_DEVICE_LOST)
            return create(device,info,alloc,out);
        return result;
    }
    return create(device,info,alloc,out);
}

inline VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL Get(VkDevice device, const char* name) {
    if (std::strcmp(name,"vkCreateShaderModule")==0)
        return reinterpret_cast<PFN_vkVoidFunction>(&Module);
    return VULKAN_HPP_DEFAULT_DISPATCHER.vkGetDeviceProcAddr(device,name);
}
#endif
} // namespace Gow113
