// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/gow125_packet.h"
#include "video_core/renderer_vulkan/gow125_copy.h"
#include "gow3_toggles.h"

namespace PackTest {
using namespace std;
namespace vk {
using Buffer = uint64_t;
using DeviceSize = uint64_t;
using DescriptorBufferInfo = array<uint64_t,3>;
using DescriptorImageInfo = array<uint64_t,3>;
using BufferView = uint64_t;
struct WriteDescriptorSet {
    uint64_t data[4];
    uint32_t descriptorCount, binding;
    const DescriptorImageInfo* pImageInfo;
    const DescriptorBufferInfo* pBufferInfo;
    const BufferView* pTexelBufferView;
};
static_assert(sizeof(WriteDescriptorSet)==64);
struct CommandBuffer {
    uint64_t* hash;
    void add(uint64_t x) { *hash=(*hash^x)*1099511628211ull; }
    void pushDescriptorSetKHR(int,int,int,span<const WriteDescriptorSet> writes) {
        for(auto& w:writes) {
            add(w.binding);
            for(unsigned i=0;i<w.descriptorCount;i++) {
                if(w.pImageInfo) for(auto x:w.pImageInfo[i]) add(x);
                if(w.pBufferInfo) for(auto x:w.pBufferInfo[i]) add(x);
                if(w.pTexelBufferView) add(w.pTexelBufferView[i]);
            }
        }
    }
    void bindVertexBuffers2(unsigned first,unsigned n,const Buffer* b,const DeviceSize* o,
                            const DeviceSize* s,const DeviceSize* strides) {
        add(first);
        for(unsigned i=0;i<n;i++) {
            add(b[i]);add(o[i]);add(s[i]);
            if(strides) add(strides[i]);
        }
    }
};
}
#include "chunk.inc"
struct Queue {
    unique_ptr<RecordChunk[]> chunks{new RecordChunk[64]};
    size_t index=0;
    uint64_t hash=0;
    vk::CommandBuffer current_cmdbuf{&hash};
    bool recording_threaded=true,direct_mode=false;
    RecordChunk& CurrentChunk(){return chunks[index];}
    void RetireChunk(){++index;assert(index<64);}
    void SyncRecording(){
        for(size_t i=0;i<=index;i++) chunks[i].Execute(current_cmdbuf);
        index=0;
    }
    vk::CommandBuffer CommandBuffer(){SyncRecording();direct_mode=true;return current_cmdbuf;}
#ifndef ASSERT
#define ASSERT assert
#endif
#include "record.inc"
};
struct Inputs {
    array<uint64_t,16> host_buffers{},host_offsets{},host_sizes{},host_strides{};
};
struct Range {unsigned first,count;};
template<bool New>
void vertex(Queue& scheduler,Inputs& v,Range changed,bool dynamic_input=true){
    const bool sendStreams=changed.count!=0;
    const unsigned num_buffers=changed.count;
    if constexpr(New){
#include "v1.inc"
    }else{
#include "v0.inc"
    }
}
template<bool New>
void desc(Queue& scheduler,span<const vk::WriteDescriptorSet> active_writes) {
    const bool uses_push_descriptors=true;
    int bind_point=1,layout=2;
    if constexpr(New){
#include "d1.inc"
    }else{
#include "d0.inc"
    }
}
struct Region {u64 srcOffset,dstOffset,size;};
template<bool New>
bool conflict(Vulkan::BarrierTracker& tree,span<const Region> copies){
    const u64 src=1,dst=2;
    auto IsBufferAccessed=[&](u64 handle,u64 offset,u64 size,bool read=false){
        Vulkan::AddressRange range{handle,offset,offset+size-1};
        return tree.FindRange(range,Vulkan::Access::Write) ||
               (read && tree.FindRange(range,Vulkan::Access::Read));
    };
    if constexpr(New){
#include "c1.inc"
        return needs_flush;
    }else{
#include "c0.inc"
        return needs_flush;
    }
}
struct Batch {
    Queue q;
    Inputs v;
    array<vk::WriteDescriptorSet,16> writes{};
    array<vk::DescriptorImageInfo,32> payload{};
    array<Region,8> regions{};
    Vulkan::BarrierTracker tree;
    uint64_t expected=0;
    unsigned hits=0;
    Batch(){
        for(unsigned j=0;j<16;j++){
            auto& w=writes[j];w.descriptorCount=1;w.binding=j;
            payload[j]={j+1,j+2,j+3};
            if(j%5==4)w.pTexelBufferView=&payload[j][0];
            else if(j%2)w.pImageInfo=&payload[j];
            else w.pBufferInfo=&payload[j];
            v.host_buffers[j]=j+1;v.host_sizes[j]=32+j;v.host_offsets[j]=64*j;
        }
        for(unsigned i=0;i<8;i++)regions[i]={i*128,i*256,64};
        tree.InsertRange({1,85,101},Vulkan::Access::Write);
        q.recording_threaded=false;issue(0);expected=q.hash;q.recording_threaded=true;
    }
    void issue(int mode){
        hits=0;q.hash=0;
        for(unsigned i=0;i<2700;i++){
            payload[0][0]=i;
            auto active=span{writes}.first(i%12 ? 10:16);
            if(mode&1)desc<true>(q,active);else desc<false>(q,active);
            v.host_offsets[1]=i;
            Range r{1,1+i%6};
            q.ReserveRecordData(24*r.count+128);
            if(mode&2)vertex<true>(q,v,r);else vertex<false>(q,v,r);
            if(i%120==0){
                regions[0].size=i%240 ? 64:96;
                hits+=(mode&4)?conflict<true>(tree,regions):conflict<false>(tree,regions);
            }
        }
#ifdef GOW125_TEST_SPARSE_COPY
        assert(hits==((mode&4)?12u:23u));
#else
        assert(hits==23u);
#endif
    }
    void verify(){
        payload[0][0]=v.host_offsets[1]=~0ull;
        q.SyncRecording();assert(q.hash==expected);
    }
};
}
namespace PackTest {
namespace vk {
enum class ImageLayout { eGeneral,eDepthStencilReadOnlyOptimal,eDepthReadOnlyOptimal,
                         eDepthReadOnlyStencilAttachmentOptimal,eDepthStencilAttachmentOptimal };
enum class AttachmentStoreOp { eNone,eStore };
}
bool noStore(int layout,int mask){
    struct Device { int version; int ApiVersion() const{return version;} } instance{mask&16?13:12};
    constexpr int VK_API_VERSION_1_3=13;
    struct DB {
        bool has_depth,depth_clear,has_stencil,stencil_clear;
        vk::ImageLayout image_layout;
    } db{bool(mask&1),bool(mask&2),bool(mask&4),bool(mask&8),vk::ImageLayout(layout)};
#include "stores.inc"
    return store125==vk::AttachmentStoreOp::eNone;
}
}
