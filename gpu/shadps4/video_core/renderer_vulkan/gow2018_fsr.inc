// SPDX-License-Identifier: GPL-2.0-or-later
// Included by vk_temporal_upscaler.cpp inside namespace Vulkan.
// CUSA07408 01.35. No guest address is stable across flips or save loads.
// Backend job markers are synchronous during RecordDispatch only.
static thread_local GpuProfiler* gowJobs109{};
extern "C" void Gow109FsrJob(const wchar_t* label) {
    if (!gowJobs109 || !label || !*label) return;
    std::string text{"FSR109 job "};
    for (unsigned i=0;i<80 && label[i];++i)
        text.push_back(label[i]>=32 && label[i]<=126 ? char(label[i]) : '?');
    gowJobs109->Mark(0xF509000000000000ull ^ std::hash<std::string>{}(text),
                     [&]{return text;});
}

void TemporalUpscaler::GowVelocity(std::span<const VideoCore::ImageId> images) {
    gow_uv = {};
    if (!gow_order.composite || !gow_scene.id || !gow_depth.id) return;
    bool paired = false;
    Input2018 candidate{};
    for (auto id : images) {
        if (!id) continue;
        const auto* im = texture_cache.TryGetImage(id,0);
        if (!im || !im->backing || im->binding.is_target ||
            (im->backing->state.access_mask & vk::AccessFlagBits2::eShaderWrite)) continue;
        if (id == gow_scene.id && im->image_uid == gow_scene.uid) paired = true;
        if (im->info.pixel_format != vk::Format::eR16G16Sfloat ||
            im->info.size.width != render_width || im->info.size.height != render_height ||
            id == gow_motion.id) continue;
        if (candidate.id && candidate.id != id) return;
        candidate = {id, im->image_uid};
    }
    if (paired) gow_uv = candidate;
}

bool TemporalUpscaler::GowSpatial110(std::span<const VideoCore::ImageId> images,
                                      u32 x,u32 y,u32 z) {
    if (!gow_spatial110 || (!gsr129 && !context) || !resources_ready || gow_decoded110 ||
        !Gow2018::fuse110(gow_profile,gow_order.next,gow_order.geometry,gow_order.composite,
                          gow_history.last,gow_history.ready,x,y,z) ||
        !gow_uv.id || !gow_depth.id || images.size()!=5 ||
        images[0]!=gow_scene.id || images[2]!=gow_uv.id || !images[4]) return false;
    auto* c=texture_cache.TryGetImage(gow_scene.id,gow_scene.uid);
    auto* d=texture_cache.TryGetImage(gow_depth.id,gow_depth.uid);
    auto* m=texture_cache.TryGetImage(gow_uv.id,gow_uv.uid);
    auto* out=texture_cache.TryGetImage(images[4],0);
    const auto valid=[&](const VideoCore::Image* im) {
        return im && im->backing && im->info.size.width==render_width &&
            im->info.size.height==render_height && im->info.resources.levels==1 &&
            im->info.resources.layers==1 && im->info.num_samples==1;
    };
    if (!valid(c) || !valid(d) || !valid(m) || !valid(out) ||
        c->image_uid!=gow_scene.uid || d->image_uid!=gow_depth.uid || m->image_uid!=gow_uv.uid ||
        c->GetImage()==out->GetImage() || out->info.pixel_format!=c->info.pixel_format ||
        c->info.pixel_format!=vk::Format::eA2B10G10R10UnormPack32 ||
        !(out->usage_flags & vk::ImageUsageFlagBits::eStorage) ||
        !(out->backing->state.access_mask & vk::AccessFlagBits2::eShaderWrite) ||
        !(c->usage_flags & vk::ImageUsageFlagBits::eSampled) ||
        !(m->usage_flags & vk::ImageUsageFlagBits::eSampled) ||
        !(d->usage_flags & vk::ImageUsageFlagBits::eSampled)) return false;
    const auto general=vk::ImageLayout::eGeneral;
    runtime.Transit(c,general,vk::PipelineStageFlagBits2::eComputeShader,vk::AccessFlagBits2::eShaderRead);
    runtime.Transit(out,general,vk::PipelineStageFlagBits2::eComputeShader,vk::AccessFlagBits2::eShaderWrite);
    runtime.FlushBarriers();
    if (auto* p=GpuProfiler::Get(); p && p->Records(&scheduler))
        p->Mark(gsr129 ? 0xF509000000000084ull : 0xF5100110ull,
                [gsr=bool(gsr129)]{return std::string{gsr ? "GSR2 fused input + guest spatial" :
                                                         "FSR110 fused input + guest spatial"};});
    const vk::ImageMemoryBarrier2 b{
        .srcStageMask=vk::PipelineStageFlagBits2::eAllCommands,
        .srcAccessMask=vk::AccessFlagBits2::eMemoryRead|vk::AccessFlagBits2::eMemoryWrite,
        .dstStageMask=vk::PipelineStageFlagBits2::eComputeShader,
        .dstAccessMask=vk::AccessFlagBits2::eShaderWrite,
        .oldLayout=vk::ImageLayout::eUndefined,.newLayout=general,.image=vk::Image(gow_rgb),
        .subresourceRange={vk::ImageAspectFlagBits::eColor,0,1,0,1}};
    const std::array<vk::DescriptorImageInfo,3> views{{
        {.imageView=CachedView(*c,c->info.pixel_format,vk::ImageAspectFlagBits::eColor),.imageLayout=general},
        {.imageView=*gow_rgb_view,.imageLayout=general},
        {.imageView=CachedView(*out,out->info.pixel_format,vk::ImageAspectFlagBits::eColor),.imageLayout=general}}};
    // Keep command recording asynchronous. Own every view and descriptor
    // until the recorder consumes this dispatch.
    // Only the parallel renderer caches consecutive compute pipeline binds.
    Gow2018::invalidateCompute110(scheduler);
    scheduler.Record([b,views,x,y,pipeline=*gow_spatial110,layout=*gow_decode_layout](vk::CommandBuffer cmd) {
        cmd.pipelineBarrier2({.imageMemoryBarrierCount=1,.pImageMemoryBarriers=&b});
        std::array<vk::WriteDescriptorSet,3> writes{};
        for (u32 i=0;i<3;++i) {
            writes[i].dstBinding=i;
            writes[i].descriptorCount=1;
            writes[i].descriptorType=i ? vk::DescriptorType::eStorageImage : vk::DescriptorType::eSampledImage;
            writes[i].pImageInfo=&views[i];
        }
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute,pipeline);
        cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute,layout,0,writes);
        cmd.dispatch(x,y,1);
    });
    gow_decoded110=gow_order.next;
    if (frame_id < 3 || frame_id%300==0)
        std::fprintf(stderr,"GOW110 fused guest resolve frame=%llu input=%ux%u\n",
                     (unsigned long long)frame_id,render_width,render_height);
    return true;
}

void TemporalUpscaler::GowGeometry(VideoCore::ImageId z, VideoCore::ImageId mv) {
    const auto generation = texture_cache.RegistryGeneration();
    if (gow_depth.id == z && gow_motion.id == mv && !gow_order.composite &&
        generation == gow_geometry_generation) return;
    auto& d = texture_cache.GetImage(z);
    auto& m = texture_cache.GetImage(mv);
    if (d.info.pixel_format != vk::Format::eD32SfloatS8Uint ||
        m.info.pixel_format != vk::Format::eR16G16Sfloat ||
        d.info.size.width != render_width || d.info.size.height != render_height ||
        m.info.size.width != render_width || m.info.size.height != render_height) return;
    if (gow_order.composite) {
        gow_scene = {};
        gow_history.drop();
    }
    gow_geometry_generation = generation;
    gow_order.start();
    gow_depth = {z, d.image_uid};
    gow_motion = {mv, m.image_uid};
    gow_hud = 0;
}

std::array<float,2> TemporalUpscaler::GowOffset(VideoCore::ImageId z) {
    // Include the depth prepass, which can precede the first five-target draw.
    const auto generation = texture_cache.RegistryGeneration();
    if (z != gow_offset_depth || generation != gow_offset_generation) {
        const auto& d = texture_cache.GetImage(z);
        gow_offset_valid = d.info.pixel_format == vk::Format::eD32SfloatS8Uint &&
            d.info.size.width == render_width && d.info.size.height == render_height;
        gow_offset_depth = z;
        gow_offset_generation = generation;
    }
    if (!gow_offset_valid) return {};
    // Avoid recomputing both series on every scene draw.
    static const auto offsets = [] {
        std::array<std::array<float,2>,32> table{};
        for (u32 i=0;i<table.size();++i)
            table[i]={Halton(i+1,2)-0.5f,Halton(i+1,3)-0.5f};
        return table;
    }();
    return offsets[gow_history.phase];
}

void TemporalUpscaler::GowInvalidate(VideoCore::ImageId color) {
    if (!gow_hud) return;
    const auto address = texture_cache.GetImage(color).info.guest_address;
    if (address != gow_hud) return;
    std::scoped_lock lock{display_mutex};
    displays[address].valid = false;
    gow_hud = 0;
}

bool TemporalUpscaler::GowHud(VideoCore::ImageId color, const VideoCore::ImageViewInfo& view,
                              Target& target) {
    if (!gow_hud || texture_cache.GetImage(color).info.guest_address != gow_hud) return false;
    std::scoped_lock lock{display_mutex};
    auto& out = displays.at(gow_hud);
    if (!out.valid || view.format != out.format) {
        out.valid = false;
        gow_hud = 0;
        return false;
    }
    target = {Mirror(vk::Image(out.image), out.views, view.format, {}),
              vk::ImageLayout::eGeneral, out.width, out.height, true};
    return true;
}

void TemporalUpscaler::GowComposite(u64 ps, VideoCore::ImageId id) {
    if (ps != 0xa78f6982 && ps != 0x1ec2004d) return;
    auto& dst = texture_cache.GetImage(id);
    const auto address = dst.info.guest_address;
    if (dst.info.pixel_format != vk::Format::eA2B10G10R10UnormPack32 ||
        dst.info.size.width != render_width || dst.info.size.height != render_height) return;
    if (ps == 0xa78f6982) {
        // Preserve the guest history write for fallback. FSR always reads
        // the pre-TAA composite, never the sharpened guest display image.
        gow_uv = {};
        gow_decoded110=0;
        gow_order.seal();
        gow_scene = {id, dst.image_uid};
        return;
    }
    if (!FrameCapture::IsDisplayBuffer(address)) return;
    auto get = [&](Input2018 input) -> VideoCore::Image* {
        if (!input.id) return nullptr;
        auto* im = texture_cache.TryGetImage(input.id, input.uid);
        if (!im || im->image_uid != input.uid || !im->backing || !(im->usage_flags & vk::ImageUsageFlagBits::eSampled) ||
            im->info.size.width != render_width || im->info.size.height != render_height ||
            im->info.resources.layers != 1 || im->info.resources.levels != 1) return nullptr;
        return im;
    };
    auto* c = get(gow_scene);
    auto* d = get(gow_depth);
    auto* m = get(gow_uv);
    const bool uv = m != nullptr;
    if (!uv) m = get(gow_motion);
    gow_uv = {};
    gow_scene = {}; gow_depth = {}; gow_motion = {};
    const auto flip = gow_order.next;
    const auto source = gow_order.consume();
    const bool decoded110 = gow_decoded110==flip;
    gow_decoded110=0;
    if (!gow_history.inputs(c,d,m,c == &dst,source,flip)) {
        static unsigned misses{};
        if (++misses <= 3 || misses%300 == 0)
            std::fprintf(stderr,"GOW2018 %s fallback color=%d depth=%d velocity=%d ordered=%d\n",
                         std::getenv("GOW2018_GSR2") ? "GSR2" : "FSR",!!c,!!d,!!m,flip == source);
        return;
    }
    const auto [w,h,ow,oh] = gow_profile;
    scheduler.EndRendering();
    if (!EnsureResources(w,h,ow,oh,false) || (!gsr129 && !context)) {
        failed = true;
        return;
    }
    // Use one display image per guest buffer, so presentation can overlap
    // recording of the next frame. Never overwrite a guest texture.
    std::unique_lock lock{display_mutex};
    auto& out = displays[address];
    out.valid = false;
    if (!out.image) {
        out.width = ow;
        out.height = oh;
        out.format = dst.info.pixel_format;
        out.image = VideoCore::UniqueImage(instance.GetDevice(),instance.GetAllocator());
        vk::ImageCreateInfo ci112{
            .flags = vk::ImageCreateFlagBits::eMutableFormat,
            .imageType = vk::ImageType::e2D, .format = out.format,
            .extent = {ow,oh,1}, .mipLevels = 1, .arrayLayers = 1,
            .samples = vk::SampleCountFlagBits::e1, .tiling = vk::ImageTiling::eOptimal,
            .usage = vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eColorAttachment |
                     vk::ImageUsageFlagBits::eTransferDst | vk::ImageUsageFlagBits::eTransferSrc,
            .initialLayout = vk::ImageLayout::eUndefined,
        };
        if (direct112) {
            auto storage = ci112;
            storage.usage |= vk::ImageUsageFlagBits::eStorage;
            const auto supported = instance.GetPhysicalDevice().getImageFormatProperties2(
                vk::PhysicalDeviceImageFormatInfo2{.format=storage.format,.type=storage.imageType,
                    .tiling=storage.tiling,.usage=storage.usage,.flags=storage.flags});
            if (supported.result == vk::Result::eSuccess &&
                supported.value.imageFormatProperties.maxExtent.width >= ow &&
                supported.value.imageFormatProperties.maxExtent.height >= oh) {
                out.image.Create(storage,true);
                out.storage112 = bool(out.image);
            }
            if (!out.storage112) {
                direct112 = false;
                std::fprintf(stderr,"GOW112 RCAS fallback: storage allocation unsupported\n");
            }
        }
        if (!out.image) out.image.Create(ci112,true);
        if (!out.image) {
            std::fprintf(stderr,"GOW2018 FSR display allocation failed, using guest output\n");
            failed=true;
            return;
        }
    }
    const auto now = std::chrono::steady_clock::now();
    const float dt = std::chrono::duration<float,std::milli>(now-last_frame).count();
    last_frame = now;
    // Fused decode already consumed the guest color. Reconstruction reads
    // the private RGB image, so only the fallback still needs a color read.
    const auto readInput126 = [&](auto* im) {
        runtime.Transit(im, vk::ImageLayout::eGeneral, vk::PipelineStageFlagBits2::eComputeShader,
                        vk::AccessFlagBits2::eShaderRead);
    };
    if (!decoded110) readInput126(c);
    readInput126(d);
    readInput126(m);
    runtime.FlushBarriers();
    auto cmd = scheduler.CommandBuffer();
    const auto transition109 = [&](vk::Image image, vk::ImageLayout from, vk::ImageLayout to,
                             vk::AccessFlags2 dst_access) {
        return vk::ImageMemoryBarrier2{
            .srcStageMask = vk::PipelineStageFlagBits2::eAllCommands,
            .srcAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite,
            .dstStageMask = vk::PipelineStageFlagBits2::eAllCommands,
            .dstAccessMask = dst_access, .oldLayout = from, .newLayout = to, .image = image,
            .subresourceRange = {vk::ImageAspectFlagBits::eColor,0,1,0,1},
        };
    };
    const auto barrier = [&](vk::Image image, vk::ImageLayout from, vk::ImageLayout to,
                             vk::AccessFlags2 access) {
        auto b = transition109(image,from,to,access);
        cmd.pipelineBarrier2({.imageMemoryBarrierCount=1,.pImageMemoryBarriers=&b});
    };
    auto* timing = GpuProfiler::Get();
    if (timing && !timing->Records(&scheduler)) timing = nullptr;
    if (timing && ![]<class P>(P* p) {
        if constexpr (requires { p->Sampling(); }) return p->Sampling();
        else return true;
    }(timing)) timing = nullptr;
    const u64 previous = timing ? timing->Current() : 0;
    auto mark109 = [&](u64 id,const char* label) {
        if (timing) timing->Mark(0xF509000000000000ull + id,[label]{return std::string(label);});
    };
    if (gsr129) mark109(128,decoded110 ? "GSR2 input transition" : "GSR2 decode");
    else mark109(1,decoded110 ? "FSR109 input transition" : "FSR109 decode");
    const auto general = vk::ImageLayout::eGeneral;
    const auto undefined = vk::ImageLayout::eUndefined;
    const auto display = vk::Image(out.image);
    const bool capture112 = Capture106::temporal.load(std::memory_order_relaxed) != 0;
    bool packed112 = direct112 && out.storage112 && !capture112;
    if (!packed112 && !EnsureOutput112(ow,oh)) {
        if (timing) timing->Resume(previous);
        gow_history.drop();
        return;
    }
    auto output = packed112 ? display : vk::Image(output_image);
    const auto rgb = vk::Image(gow_rgb);
    if (!decoded110) {
        barrier(rgb,undefined,general,vk::AccessFlagBits2::eShaderWrite);
        const vk::DescriptorImageInfo packed{
            .imageView=CachedView(*c,c->info.pixel_format,vk::ImageAspectFlagBits::eColor),
            .imageLayout=general};
        const vk::DescriptorImageInfo linearized{.imageView=*gow_rgb_view,.imageLayout=general};
        const std::array<vk::WriteDescriptorSet,2> writes{{
            {.dstBinding=0,.descriptorCount=1,.descriptorType=vk::DescriptorType::eSampledImage,
             .pImageInfo=&packed},
            {.dstBinding=1,.descriptorCount=1,.descriptorType=vk::DescriptorType::eStorageImage,
             .pImageInfo=&linearized},
        }};
        cmd.bindPipeline(vk::PipelineBindPoint::eCompute,*gow_decode);
        cmd.pushDescriptorSetKHR(vk::PipelineBindPoint::eCompute,*gow_decode_layout,0,writes);
        cmd.dispatch((w+7)/8,(h+7)/8,1);
    }
    auto rgbLayout = general;
    if (Capture106::decoded.load(std::memory_order_relaxed)) {
        const auto src = vk::ImageLayout::eTransferSrcOptimal;
        barrier(rgb,general,src,vk::AccessFlagBits2::eTransferRead);
        Capture106::Save(instance,scheduler,cmd,rgb,src,vk::Format::eR16G16B16A16Sfloat,
                         w,h,true,"input",frame_id+1,true);
        rgbLayout = src;
    }
    std::array transitions109{
        transition109(rgb,rgbLayout,general,vk::AccessFlagBits2::eShaderRead),
        transition109(output,undefined,general,vk::AccessFlagBits2::eShaderWrite)};
    // Private decode output has one writer and one reader, both compute.
    // Capture inserts a transfer and retains the conservative scopes.
    if (rgbLayout == general) {
        auto& ready = transitions109[0];
        ready.srcStageMask = vk::PipelineStageFlagBits2::eComputeShader;
        ready.srcAccessMask = vk::AccessFlagBits2::eShaderWrite;
        ready.dstStageMask = vk::PipelineStageFlagBits2::eComputeShader;
    }
    // SGSR2 submits these with the history transitions before its first dispatch.
    if (!gsr129)
        cmd.pipelineBarrier2({.imageMemoryBarrierCount=2,.pImageMemoryBarriers=transitions109.data()});
    const auto read = [&](VideoCore::Image* im, vk::ImageAspectFlagBits aspect) {
        return Describe(im->GetImage(),im->info.pixel_format,w,h,im->usage_flags,aspect,
                        FFX_VK_PORTABLE_RESOURCE_STATE_GENERIC_READ);
    };
    FfxVkPortableUpscaleDispatchInfo info{};
    info.structSize = sizeof(info);
    info.commandBuffer = cmd;
    info.color = Describe(rgb,vk::Format::eR16G16B16A16Sfloat,w,h,
        vk::ImageUsageFlagBits::eSampled | vk::ImageUsageFlagBits::eStorage,
        vk::ImageAspectFlagBits::eColor,FFX_VK_PORTABLE_RESOURCE_STATE_GENERIC_READ);
    info.depth = read(d,vk::ImageAspectFlagBits::eDepth);
    info.motionVectors = read(m,vk::ImageAspectFlagBits::eColor);
    info.output = Describe(output,packed112 ? out.format : vk::Format::eR16G16B16A16Sfloat,ow,oh,
        vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
        vk::ImageUsageFlagBits::eTransferSrc, vk::ImageAspectFlagBits::eColor,
        FFX_VK_PORTABLE_RESOURCE_STATE_UNORDERED_ACCESS);
    if (packed112) info.output.usage |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    info.exposure.structSize = sizeof(info.exposure);
    info.reactiveMask.structSize = sizeof(info.reactiveMask);
    info.transparencyAndCompositionMask.structSize = sizeof(info.transparencyAndCompositionMask);
    const auto n = gow_history.phase+1;
    info.jitterOffset = {Halton(n,2)-0.5f, Halton(n,3)-0.5f};
    const auto scale = uv ? gow_profile.uvScale() : gow_profile.scale();
    info.motionVectorScale = {scale[0],scale[1]};
    info.renderSize = {w,h};
    info.outputSize = {ow,oh};
    info.frameTimeMilliseconds = dt>0 && dt<150 ? dt : 16.667f;
    info.preExposure = 1.0f;
    info.cameraNear = 0.1f;
    info.cameraFar = 3000.0f;
    info.cameraVerticalFovRadians = 1.0471976f;
    info.viewSpaceToMeters = 1.0f;
    info.sharpness = 0.2f;
    info.enableSharpening = VK_TRUE;
    info.reset = (gow_used_uv != uv || gow_history.restart(flip,dt)) ? VK_TRUE : VK_FALSE;
    info.frameId = frame_id++;
    if (!gsr129 && Capture106::temporal.load(std::memory_order_relaxed))
        std::fprintf(stderr,"GOW107 FSR seq=%llu phase=%u jitter=%.4f,%.4f motion=%s scale=%.1f,%.1f dt=%.2f reset=%d\n",
            (unsigned long long)info.frameId+1,unsigned(n),Halton(n,2)-0.5f,Halton(n,3)-0.5f,
            uv ? "TAA-UV" : "MRT4",scale[0],scale[1],dt,int(info.reset));
    FfxVkPortableUpscaleCreateInfo create{};
    create.structSize = sizeof(create);
    create.maxRenderSize = {w,h};
    create.maxOutputSize = {ow,oh};
    if (!gow_history.dispatch([&] {
            if (gsr129) return true;
            auto issues = ffxVkPortableValidateUpscaleDispatchInfo(&create,&info);
            // A portable backend can reject a format the Vulkan driver accepts.
            // Only retry before recording, never replay a partially recorded job.
            if (issues && packed112 && EnsureOutput112(ow,oh)) {
                PrintIssues("GOW112 packed output validation",issues);
                output = vk::Image(output_image);
                barrier(output,undefined,general,vk::AccessFlagBits2::eShaderWrite);
                info.output = Describe(output,vk::Format::eR16G16B16A16Sfloat,ow,oh,
                    vk::ImageUsageFlagBits::eStorage | vk::ImageUsageFlagBits::eSampled |
                    vk::ImageUsageFlagBits::eTransferSrc,vk::ImageAspectFlagBits::eColor,
                    FFX_VK_PORTABLE_RESOURCE_STATE_UNORDERED_ACCESS);
                issues = ffxVkPortableValidateUpscaleDispatchInfo(&create,&info);
                if (!issues) direct112 = packed112 = false;
            }
            if (issues) PrintIssues("GOW2018 FSR",issues);
            return !issues;
        }, [&] {
            if (gsr129) {
#include "gow129_record.inc"
            }
            mark109(2,"FSR109 reconstruction");
            gowJobs109 = timing;
            const auto status = ffxVkPortableUpscaleContextRecordDispatch(context,&info);
            gowJobs109 = nullptr;
            return status == FFX_VK_PORTABLE_OK;
        })) {
        if (timing) timing->Resume(previous);
        std::fprintf(stderr,"GOW2018 temporal dispatch failed, restoring guest presentation\n");
        failed = true;
        return;
    }
    if (packed112) {
        out.capture106 = 0;
        if (gsr129) mark109(131,"GSR2 output to HUD");
        else mark109(5,"FSR109 RCAS10 to HUD");
        barrier(display,general,general,vk::AccessFlagBits2::eColorAttachmentRead |
            vk::AccessFlagBits2::eColorAttachmentWrite | vk::AccessFlagBits2::eShaderRead);
    } else {
        if (gsr129) mark109(131,"GSR2 output to HUD");
        else mark109(3,"FSR109 output transition and capture");
        // Format conversion only, never scale twice. Preserve 10-bit encoded
        // color for the guest HUD and the presenter's existing sRGB decode.
        barrier(output,general,vk::ImageLayout::eTransferSrcOptimal,vk::AccessFlagBits2::eTransferRead);
        out.capture106 = Capture106::Save(instance,scheduler,cmd,output,vk::ImageLayout::eTransferSrcOptimal,
            vk::Format::eR16G16B16A16Sfloat,ow,oh,true,gsr129 ? "gsr2" : "fsr31",info.frameId+1) ? info.frameId+1 : 0;
        if (!gsr129) mark109(4,"FSR109 FP16 to display");
        barrier(display,undefined,vk::ImageLayout::eTransferDstOptimal,vk::AccessFlagBits2::eTransferWrite);
        vk::ImageBlit region{};
        region.srcSubresource = region.dstSubresource = vk::ImageSubresourceLayers{vk::ImageAspectFlagBits::eColor,0,0,1};
        region.srcOffsets[1] = region.dstOffsets[1] = vk::Offset3D{int(ow),int(oh),1};
        cmd.blitImage(output,vk::ImageLayout::eTransferSrcOptimal,display,
                      vk::ImageLayout::eTransferDstOptimal,region,vk::Filter::eNearest);
        barrier(display,vk::ImageLayout::eTransferDstOptimal,general,
                vk::AccessFlagBits2::eColorAttachmentRead | vk::AccessFlagBits2::eColorAttachmentWrite |
                vk::AccessFlagBits2::eShaderRead);
    }
    if (!gsr129 && (frame_id <= 2 || frame_id%300 == 0 || capture112))
        std::fprintf(stderr,"GOW112 FSR direct10=%d capture=%d fused=%d seq=%llu\n",
            int(packed112),int(capture112),int(decoded110),(unsigned long long)frame_id);
    if (timing) timing->Resume(previous);
    out.valid = true;
    gow_hud = address;
    gow_used_uv = uv;
    gow_history.accept(flip,gow_profile);
    if (!gsr129 && (frame_id <= 2 || frame_id%300 == 0))
        std::fprintf(stderr,"GOW2018 FSR dispatch=%llu reset=%d motion=%s input=%ux%u output=%ux%u\n",
                     (unsigned long long)frame_id,int(info.reset),uv ? "TAA-UV" : "MRT4",w,h,ow,oh);
}
