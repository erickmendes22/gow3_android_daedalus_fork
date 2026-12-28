// SPDX-License-Identifier: GPL-2.0-or-later
#include "../../../../src/session_part.h"
#include <condition_variable>
#include <cerrno>
#include <chrono>
#include <memory>
#include <unordered_map>
#include <semaphore>

// Runs on the command processor, never on the UI or the guest CPU.
// Keep the processor at the same boundary until RAM has committed.
struct GowCheckpoint {
    using GPU=AmdGpu::Liverpool;
    using Cache=VideoCore::TextureCache;
    using Image=VideoCore::Image;
    using Flags=VideoCore::ImageFlagBits;
    using Buffer=VideoCore::Buffer;
    struct Target {
        std::unique_ptr<Image> copy;
        u64 generation,hash;
        decltype(Image::mip_hashes) mips;
        Flags flags;
        VAddr start,end;
        vk::Image original;
    };
    struct Frame {
        decltype(GPU::regs) regs{};
        decltype(GPU::last_cb_extent) color{};
        decltype(GPU::last_db_extent) depth{};
        u64 checksum{};
        std::array<AmdGpu::ComputeProgram,GPU::NumTotalQueues> programs{};
        decltype(Cache::alias_states) aliases;
        decltype(Cache::surface_metas) metas;
        std::unordered_map<u64,Target> targets;
        std::unique_ptr<Buffer> gds;
    };
    struct Request {
        std::atomic<int> phase{0};
        std::binary_semaphore staged{0},decision{0},done{0};
        int result=EBUSY;
        bool apply=false;
    };
    Vulkan::Rasterizer &r;
    GPU &gpu;
    std::unique_ptr<Frame> saved;
    std::shared_ptr<Request> active;
    explicit GowCheckpoint(Vulkan::Rasterizer& rr):r(rr),gpu(*rr.liverpool) {}
    void copy_gds(Frame& f,bool load) {
        auto* live=r.buffer_cache.GetGdsBuffer();
        if(!load) f.gds=std::make_unique<Buffer>(r.instance,0,live->SizeBytes(),VideoCore::MemoryType::Stream,"Session GDS");
        const std::array<vk::BufferCopy,1> range{{{0,0,live->SizeBytes()}}};
        r.runtime.CopyBuffer(load?f.gds.get():live,load?live:f.gds.get(),range);
    }
    int capture(Frame& f) {
        Cache& c=r.texture_cache;
        f.regs=gpu.regs; f.color=gpu.last_cb_extent; f.depth=gpu.last_db_extent;
        // Idle slots still retain compute registers. Save every fixed queue slot.
        static_assert(GPU::NumTotalQueues == std::tuple_size_v<decltype(gpu.mapped_queues)>);
        f.checksum=gpu.gfx_reg_checksum;
        for(u32 i=0;i<GPU::NumTotalQueues;i++) f.programs[i]=gpu.mapped_queues[i].cs_state;
        f.aliases=c.alias_states; f.metas=c.surface_metas;
        copy_gds(f,false);
        u64 bytes=0;
        for(auto& im:c.slot_images) {
            if(!(im.flags & Flags::Registered) || !(im.flags & Flags::GpuModified)) continue;
            if(!im.backing || im.scene_proxy) return ENOTSUP;
            bytes+=im.GetHostImageSize();
            if(bytes>(1536ull<<20)) return ENOSPC;
            auto twin=std::make_unique<Image>(c.instance,c.runtime,c.slot_image_views,im.info,true);
            if(!twin->backing || !twin->GetImage()) return ENOMEM;
            if(!r.runtime.CopySessionImage(&im,twin.get())) return ENOTSUP;
            f.targets.emplace(im.image_uid,Target{std::move(twin),im.alias_generation,
                im.hash,im.mip_hashes,im.flags,im.track_addr,im.track_addr_end,im.GetImage()});
        }
        return 0;
    }
    int compatible(Frame& f) {
        size_t found=0;
        for(auto& im:r.texture_cache.slot_images) {
            if(!(im.flags & Flags::Registered)) continue;
            auto it=f.targets.find(im.image_uid);
            if(it==f.targets.end()) continue;
            auto& t=it->second;
            if(!im.backing || im.scene_proxy || im.GetImage()!=t.original ||
               im.track_addr!=t.start || im.track_addr_end!=t.end) return ESTALE;
            ++found;
        }
        return found==f.targets.size()?0:ESTALE;
    }
    void restore(Frame& f) {
        auto& c=r.texture_cache;
        r.buffer_cache.SessionBuffers(true);
        copy_gds(f,true);
        gpu.regs=f.regs; gpu.last_cb_extent=f.color; gpu.last_db_extent=f.depth;
        gpu.gfx_reg_checksum=f.checksum;
        for(u32 i=0;i<GPU::NumTotalQueues;i++) gpu.mapped_queues[i].cs_state=f.programs[i];
        gpu.pending_fences.clear(); r.pipe_synced=false;
        for(auto live=c.alias_states.begin();live!=c.alias_states.end();++live) {
            auto& state=live.value(); const auto key=live->first;
            auto it=f.aliases.find(key);
            if(it==f.aliases.end()) state.ResetAuthority();
            else {auto count=state.members; state=it->second; state.members=count;}
        }
        for(auto live=c.surface_metas.begin();live!=c.surface_metas.end();++live) {
            auto& meta=live.value(); const auto key=live->first;
            auto it=f.metas.find(key);
            if(it!=f.metas.end() && it->second.owner_uid==meta.owner_uid) meta=it->second;
        }
        for(auto& im:c.slot_images) {
            if(!(im.flags & Flags::Registered)) continue;
            auto it=f.targets.find(im.image_uid);
            if(it==f.targets.end()) {
                im.flags &= ~(Flags::GpuModified|Flags::GpuDirty);
                im.flags |= Flags::CpuDirty;
                im.alias_generation=0; im.hash=0;
                for(auto& h:im.mip_hashes) h=0;
                continue;
            }
            auto& t=it->second;
            if(!r.runtime.CopySessionImage(t.copy.get(),&im)) std::abort();
            im.flags=t.flags; im.alias_generation=t.generation;
            im.hash=t.hash; im.mip_hashes=t.mips;
        }
        r.Finish();
    }
    void process(Request& q,bool load) {
        if(gpu.num_submits || (load && !saved)) {q.staged.release();return;}
        r.DrainDrawPipe(); r.WaitDeferredSignals(); r.WaitHostCopies(); r.Finish();
        if(!load) r.buffer_cache.SessionBuffers(false);
        r.Finish();
        auto& c=r.texture_cache;
        std::unique_lock guard(c.mutex);
        c.ApplyBackingWrites();
        std::unique_ptr<Frame> tmp;
        if(!load) tmp=std::make_unique<Frame>();
        q.result=load?compatible(*saved):capture(*tmp);
        r.Finish();
        q.staged.release();
        if(q.result) return;
        q.decision.acquire();
        if(q.apply) {
            if(load) restore(*saved);
            else saved=std::move(tmp);
        }
        guard.unlock();
        q.done.release();
    }
    static int stage(void* p,int load) {
        auto* s=static_cast<GowCheckpoint*>(p);
        auto q=std::make_shared<Request>();
        s->gpu.SendCommand([s,q,load] {
            int expected=0;
            if(q->phase.compare_exchange_strong(expected,1)) s->process(*q,load);
        });
        if(!q->staged.try_acquire_for(std::chrono::seconds(3))) {
            int expected=0;
            if(q->phase.compare_exchange_strong(expected,2)) return ETIMEDOUT;
            q->staged.acquire();
        }
        if(!q->result) s->active=q;
        return q->result;
    }
    static void finish(void* p,bool apply) {
        auto q=std::move(static_cast<GowCheckpoint*>(p)->active);
        q->apply=apply; q->decision.release(); q->done.acquire();
    }
    static void clear(void* p) {
        auto* s=static_cast<GowCheckpoint*>(p);
        s->gpu.SendCommand<true>([s]{s->saved.reset();});
    }
    static int bind(SessionPart* out) {
        auto* r=Core::Memory::Instance()->GetRasterizer();
        if(!r || !r->liverpool) return ENODEV;
        static auto* s=new GowCheckpoint(*r);
        *out={s,stage,[](void* p,int){finish(p,true);},[](void* p,int){finish(p,false);},clear};
        return 0;
    }
};
extern "C" __attribute__((visibility("default"))) int gow3gpu_session_graphics(SessionPart* out) {
    return GowCheckpoint::bind(out);
}
