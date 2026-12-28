// SPDX-License-Identifier: GPL-2.0-or-later
// Included in namespace Vulkan. The Android selection is immutable for the process.
struct GsrParams129 {
    u32 w,h,ow,oh;
    float iw,ih,iow,ioh,jx,jy,uvx,uvy,tanHalfFovX;
    u32 reset;
};
static_assert(sizeof(GsrParams129)==56 && offsetof(GsrParams129,reset)==52);

bool TemporalUpscaler::InitGsr129(u32 w,u32 h,u32 ow,u32 oh) {
    if (instance.MaxPushDescriptors()<5) return false;
    const auto device=instance.GetDevice();
    const auto fp16=vk::Format::eR16G16B16A16Sfloat;
    const auto flags=instance.GetPhysicalDevice().getFormatProperties(fp16).optimalTilingFeatures;
    if (!(flags & vk::FormatFeatureFlagBits::eSampledImageFilterLinear)) return false;
    auto state=std::make_unique<Gsr129>();
    auto& g=*state;
    const auto stage=vk::ShaderStageFlagBits::eCompute;
    std::array<vk::DescriptorSetLayoutBinding,5> bindings{};
    for (u32 i=0;i<5;++i)
        bindings[i]={.binding=i,.descriptorType=i<2 ? vk::DescriptorType::eStorageImage :
            vk::DescriptorType::eCombinedImageSampler,.descriptorCount=1,.stageFlags=stage};
    auto set=device.createDescriptorSetLayoutUnique({
        .flags=vk::DescriptorSetLayoutCreateFlagBits::ePushDescriptorKHR,
        .bindingCount=5,.pBindings=bindings.data()});
    if (set.result!=vk::Result::eSuccess) return false;
    g.set=std::move(set.value);
    const vk::PushConstantRange range{.stageFlags=stage,.offset=0,.size=sizeof(GsrParams129)};
    auto layout=device.createPipelineLayoutUnique({
        .setLayoutCount=1,.pSetLayouts=&*g.set,.pushConstantRangeCount=1,.pPushConstantRanges=&range});
    if (layout.result!=vk::Result::eSuccess) return false;
    g.layout=std::move(layout.value);
    for (u32 i=0;i<2;++i) {
        const auto filter=i ? vk::Filter::eLinear : vk::Filter::eNearest;
        const auto clamp=vk::SamplerAddressMode::eClampToEdge;
        auto sampler=device.createSamplerUnique({.magFilter=filter,.minFilter=filter,
            .mipmapMode=vk::SamplerMipmapMode::eNearest,.addressModeU=clamp,
            .addressModeV=clamp,.addressModeW=clamp});
        if (sampler.result!=vk::Result::eSuccess) return false;
        g.sampler[i]=std::move(sampler.value);
        const auto module=i ? CompileSPV(SGSR2_UPSCALE_COMP,device) :
                              CompileSPV(SGSR2_CONVERT_COMP,device);
        auto pipeline=device.createComputePipelineUnique({},vk::ComputePipelineCreateInfo{
            .stage={.stage=stage,.module=module,.pName="main"},.layout=*g.layout});
        device.destroyShaderModule(module);
        if (pipeline.result!=vk::Result::eSuccess) return false;
        g.pipe[i]=std::move(pipeline.value);
    }
    // Motion + depth clip, packed YCoCg and two independent temporal histories.
    for (u32 i=0;i<4;++i) {
        const auto format=i==1 ? vk::Format::eR32Uint : fp16;
        g.image[i]=VideoCore::UniqueImage(device,instance.GetAllocator());
        g.image[i].Create(vk::ImageCreateInfo{
            .imageType=vk::ImageType::e2D,.format=format,
            .extent={i<2?w:ow,i<2?h:oh,1},.mipLevels=1,.arrayLayers=1,
            .samples=vk::SampleCountFlagBits::e1,.tiling=vk::ImageTiling::eOptimal,
            .usage=vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled,
            .initialLayout=vk::ImageLayout::eUndefined},true);
        if (!g.image[i]) return false;
        auto view=device.createImageViewUnique({
            .image=vk::Image(g.image[i]),.viewType=vk::ImageViewType::e2D,.format=format,
            .subresourceRange={vk::ImageAspectFlagBits::eColor,0,1,0,1}});
        if (view.result!=vk::Result::eSuccess) return false;
        g.view[i]=std::move(view.value);
    }
    gsr129=std::move(state);
    return true;
}
