// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vk_mem_alloc.h>
namespace Vulkan::Capture106 {
inline std::atomic<unsigned> temporal{}, finalOutput{}, decoded{};
inline void Begin() {
    if (std::getenv("GOW2018_FSR")) {
        decoded.store(3);
        temporal.store(3);
        finalOutput.store(3);
    }
}
inline void End() { decoded.store(0); temporal.store(0); finalOutput.store(0); }
template<class Device, class Queue>
bool Save(const Device& device, Queue& queue, vk::CommandBuffer cmd, vk::Image image,
          vk::ImageLayout layout, vk::Format format, unsigned w, unsigned h,
          bool beforeBlit, const char* stage, unsigned long long sequence, bool input = false) {
    auto& remaining = input ? decoded : (beforeBlit ? temporal : finalOutput);
    auto n = remaining.load(std::memory_order_relaxed);
    if (!n) return false;
    if (input) {
        if (!((w==640 && h==360) || (w==754 && h==424) || (w==854 && h==480) ||
              (w==960 && h==540) || (w==1280 && h==720))) return false;
    } else if (!((w==1280 && h==720) || (w==1920 && h==1080))) return false;
    unsigned bpp;
    switch (format) {
    case vk::Format::eR16G16B16A16Sfloat: bpp=8; break;
    case vk::Format::eB8G8R8A8Srgb: case vk::Format::eB8G8R8A8Unorm:
    case vk::Format::eR8G8B8A8Srgb: case vk::Format::eR8G8B8A8Unorm:
    case vk::Format::eA2B10G10R10UnormPack32: case vk::Format::eA2R10G10B10UnormPack32:
        bpp=4; break;
    default: return false;
    }
    const char* dir = std::getenv("GOW2018_CAPTURE_DIR");
    if (!dir || !*dir || !remaining.compare_exchange_strong(n,n-1)) return false;
    const VkBufferCreateInfo ci{.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size=VkDeviceSize(w)*h*bpp,.usage=VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    const VmaAllocationCreateInfo ac{
        .flags=VMA_ALLOCATION_CREATE_MAPPED_BIT | VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT,
        .usage=VMA_MEMORY_USAGE_AUTO_PREFER_HOST};
    auto allocator=device.GetAllocator();
    VkBuffer buffer{};
    VmaAllocation alloc{};
    VmaAllocationInfo info{};
    if (vmaCreateBuffer(allocator,&ci,&ac,&buffer,&alloc,&info)!=VK_SUCCESS) {
        std::fprintf(stderr,"GOW106 capture allocation failed %s\n",stage);
        return false;
    }
    const vk::MemoryBarrier2 ready{.srcStageMask=vk::PipelineStageFlagBits2::eAllCommands,
        .srcAccessMask=vk::AccessFlagBits2::eMemoryWrite,
        .dstStageMask=vk::PipelineStageFlagBits2::eTransfer,
        .dstAccessMask=vk::AccessFlagBits2::eTransferRead};
    cmd.pipelineBarrier2({.memoryBarrierCount=1,.pMemoryBarriers=&ready});
    cmd.copyImageToBuffer(image,layout,buffer,vk::BufferImageCopy{
        .imageSubresource={vk::ImageAspectFlagBits::eColor,0,0,1},.imageExtent={w,h,1}});
    const vk::MemoryBarrier2 host{.srcStageMask=vk::PipelineStageFlagBits2::eTransfer,
        .srcAccessMask=vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask=vk::PipelineStageFlagBits2::eHost,.dstAccessMask=vk::AccessFlagBits2::eHostRead};
    cmd.pipelineBarrier2({.memoryBarrierCount=1,.pMemoryBarriers=&host});
    char name[192];
    std::snprintf(name,sizeof(name),"/fsr106_%s_%u_seq%llu_%ux%u_vk%u_%ubpp.raw",
        stage,4-n,sequence,w,h,unsigned(format),bpp*8);
    queue.DeferPriorityOperation([allocator,buffer,alloc,info,size=ci.size,file=std::string(dir)+name] {
        const auto tmp=file+".part";
        bool ok=false;
        if (info.pMappedData && vmaInvalidateAllocation(allocator,alloc,0,VK_WHOLE_SIZE)==VK_SUCCESS) {
            if (auto* f=std::fopen(tmp.c_str(),"wb")) {
                const bool written=std::fwrite(info.pMappedData,1,size,f)==size;
                ok=std::fclose(f)==0 && written && std::rename(tmp.c_str(),file.c_str())==0;
            }
        }
        if (!ok) std::remove(tmp.c_str());
        std::fprintf(stderr,"GOW106 capture ok=%d bytes=%llu file=%s\n",int(ok),
                     (unsigned long long)size,file.c_str());
        vmaDestroyBuffer(allocator,buffer,alloc);
    });
    return true;
}
}
