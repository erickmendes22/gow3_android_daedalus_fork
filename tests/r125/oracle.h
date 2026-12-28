// SPDX-License-Identifier: GPL-2.0-or-later
namespace PackTest {
void check() {
    mt19937 rng(125);
    Vulkan::BarrierTracker tree;
    unsigned avoided=0, required=0;
    for(int i=0;i<100000;i++){
        tree.Clear();
        vector<Region> copies(1+rng()%24);
        for(auto& r:copies) r={rng()%4096,rng()%4096,1+rng()%96};
        bool expected=false;
        for(unsigned n=1+rng()%7;n;n--){
            u64 id=1+rng()%2,lo=rng()%4096,hi=lo+rng()%100;
            bool write=rng()%2;
            tree.InsertRange({id,lo,hi},write?Vulkan::Access::Write:Vulkan::Access::Read);
            for(auto r:copies){
                u64 start=id==1?r.srcOffset:r.dstOffset;
                expected|=(id==2||write)&&lo<start+r.size&&hi>=start;
            }
        }
        bool a=conflict<false>(tree,copies),b=conflict<true>(tree,copies);
        assert((!expected||b)&&(!b||a));
#ifdef GOW125_TEST_SPARSE_COPY
        assert(b==(copies.size()>16?a:expected));
#else
        assert(a==b);
#endif
        required+=expected;avoided+=a&&!b;
    }
    cerr<<"necessary="<<required<<" avoided="<<avoided<<"\n";
    Batch b;
    for(int i=0;i<10000;i++){
        for(auto& w:b.writes)w.descriptorCount=1+rng()%8;
        for(auto& w:b.writes)if(w.pTexelBufferView)w.pTexelBufferView=b.v.host_sizes.data();
        Range r{unsigned(rng()%8),unsigned(1+rng()%8)};
        bool dynamic=i%3;
        if(!dynamic)r.first=0;
        b.q.recording_threaded=false;
        b.q.hash=0;
        desc<false>(b.q,b.writes);
        vertex<false>(b.q,b.v,r,dynamic);
        auto expected=b.q.hash;
        b.q.recording_threaded=true;
        b.q.hash=0;
        b.q.CurrentChunk().Allocate(RecordChunk::Capacity-1,1);
        desc<true>(b.q,b.writes);
        vertex<true>(b.q,b.v,r,dynamic);
        b.v.host_sizes[0]++;b.payload[0][0]++;
        b.q.SyncRecording();
        assert(b.q.hash==expected);
    }
    vector<vk::WriteDescriptorSet> big(2048,b.writes[0]);
    desc<true>(b.q,big);
    assert(b.q.direct_mode);
    for(int layout=0;layout<5;layout++)for(int mask=0;mask<32;mask++){
        bool can=(mask&1)&&!(mask&2)&&!(mask&8)&&(mask&16)&&
                 (layout==1||(layout==2&&!(mask&4)));
        assert(noStore(layout,mask)==can);
    }
}
}
