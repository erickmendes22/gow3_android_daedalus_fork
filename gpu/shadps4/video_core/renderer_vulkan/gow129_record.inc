// SPDX-License-Identifier: GPL-2.0-or-later
// Inside GowComposite after the shared pre-TAA decode and input transitions.
auto& g=*gsr129;
auto& storage=packed112 ? out.storageView129 : output_view;
if (!storage) {
    auto view=instance.GetDevice().createImageViewUnique({
        .image=output,.viewType=vk::ImageViewType::e2D,
        .format=packed112 ? out.format : vk::Format::eR16G16B16A16Sfloat,
        .subresourceRange={vk::ImageAspectFlagBits::eColor,0,1,0,1}});
    if (view.result!=vk::Result::eSuccess) return false;
    storage=std::move(view.value);
}
const auto rd=vk::AccessFlagBits2::eShaderRead;
const auto wr=vk::AccessFlagBits2::eShaderWrite;
const auto compute=vk::PipelineStageFlagBits2::eComputeShader;
auto sync=[&](u32 i,bool read,bool first) {
    auto b=transition109(vk::Image(g.image[i]),first?undefined:general,general,read?rd:wr);
    b.srcStageMask=b.dstStageMask=compute;
    b.srcAccessMask=first ? vk::AccessFlags2{} : vk::AccessFlags2(read?wr:rd);
    return b;
};
const u32 prev=2+g.previous,next=2+(1-g.previous);
const std::array start{transitions109[0],transitions109[1],
                       sync(0,false,!g.started),sync(1,false,!g.started),
                       sync(prev,true,!g.started),sync(next,false,!g.started)};
cmd.pipelineBarrier2({.imageMemoryBarrierCount=u32(start.size()),.pImageMemoryBarriers=start.data()});
// Signed current-to-previous displacement. UV includes camera motion. MRT4 is NDC Y up.
// Never accumulate unverified camera history when only object velocities are present.
const GsrParams129 push{w,h,ow,oh,1.f/w,1.f/h,1.f/ow,1.f/oh,
    info.jitterOffset.x,info.jitterOffset.y,scale[0]/w,scale[1]/h,
    std::tan(info.cameraVerticalFovRadians*0.5f)*float(w)/float(h),
    u32(!g.started || info.reset || !uv)};
auto pass=[&](u32 index,std::array<vk::ImageView,5> images,u32 x,u32 y) {
    std::array<vk::DescriptorImageInfo,5> desc{};
    std::array<vk::WriteDescriptorSet,5> writes{};
    for (u32 k=0;k<5;++k) {
        desc[k].imageView=images[k];
        desc[k].imageLayout=general;
        if (k>=2) desc[k].sampler=*g.sampler[index && k==2 ? 1 : 0];
        writes[k]={.dstBinding=k,.descriptorCount=1,
            .descriptorType=k<2 ? vk::DescriptorType::eStorageImage :
                                   vk::DescriptorType::eCombinedImageSampler,
            .pImageInfo=&desc[k]};
    }
    cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*g.pipe[index]);
    cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute,*g.layout,0,writes);
    cmd.pushConstants(*g.layout,vk::ShaderStageFlagBits::eCompute,0,sizeof(push),&push);
    cmd.dispatch((x+7)/8,(y+7)/8,1);
};
Gow2018::invalidateCompute110(scheduler);
mark109(129,"GSR2 convert");
pass(0,{*g.view[0],*g.view[1],*gow_rgb_view,
        CachedView(*d,d->info.pixel_format,vk::ImageAspectFlagBits::eDepth),
        CachedView(*m,m->info.pixel_format,vk::ImageAspectFlagBits::eColor)},w,h);
const std::array ready{sync(0,true,false),sync(1,true,false)};
cmd.pipelineBarrier2({.imageMemoryBarrierCount=2,.pImageMemoryBarriers=ready.data()});
mark109(130,"GSR2 upscale");
pass(1,{*storage,*g.view[next],*g.view[prev],*g.view[0],*g.view[1]},ow,oh);
g.previous^=1;
g.started=true;
if (frame_id<=2 || frame_id%300==0 || capture112)
    std::fprintf(stderr,"GOW129 GSR2 %ux%u -> %ux%u jitter=%.4f,%.4f uv=%d reset=%u direct10=%d\n",
                 w,h,ow,oh,push.jx,push.jy,int(uv),push.reset,int(packed112));
return true;
