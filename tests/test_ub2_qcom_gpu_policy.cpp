// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_qcom_gpu_policy.h"
#include <cassert>
#include <vector>
using namespace Vulkan::Ub2QcomGpu;
int main() {
    static_assert(Qualified(true,true,true,false,false,"Adreno (TM) 840"));
    static_assert(!Qualified(true,true,true,false,false,"Adreno (TM) 660"));
    static_assert(!Qualified(true,true,true,true,false,"Adreno (TM) 840"));
    static_assert(!Qualified(true,false,true,false,false,"Adreno (TM) 840"));
    static_assert(!Qualified(true,true,false,false,false,"Adreno (TM) 840"));
    static_assert(!Qualified(true,true,true,false,true,"Adreno (TM) 840"));
    static_assert(UniformLevel(true,true,true,65536,12)==3);
    static_assert(!UniformLevel(true,false,true,65536,12));
    static_assert(!UniformLevel(true,true,false,65536,12));
    static_assert(!UniformLevel(true,true,true,1024,12));
    static_assert(!UniformLevel(true,true,true,65536,0));
    static_assert(UniformRange(3,65536)==16384 && UniformRange(2,65536)==65536);
    static_assert(DepthOnlyPipeline(true,true,false,true,false,false,false,true));
    static_assert(!DepthOnlyPipeline(true,true,true,true,false,false,false,true));
    static_assert(!DepthOnlyPipeline(true,true,false,true,true,false,false,true));
    static_assert(!DepthOnlyPipeline(true,true,false,true,false,false,true,true));
    static_assert(!DepthOnlyPipeline(true,true,false,true,false,false,false,false));
    std::vector<std::uint32_t> color{0x07230203,0x00010000,0,32,0,
        (2u<<16)|17u,1,(3u<<16)|14u,0,1,
        (5u<<16)|15u,4,1,0x6e69616d,0,(3u<<16)|16u,1,7,
        (4u<<16)|32u,2,3,4,(4u<<16)|59u,2,5,3,
        (3u<<16)|62u,5,6};
    assert(ColorExportsOnly(color));
    auto bad=color; bad.push_back((1u<<16)|252u); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(4u<<16)|71u,5,11,22}); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(4u<<16)|71u,5,11,20}); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(4u<<16)|71u,5,11,5014}); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(4u<<16)|32u,7,12,4,(4u<<16)|59u,7,8,12,
                                     (3u<<16)|62u,8,6}); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(4u<<16)|99u,1,2,3}); assert(!ColorExportsOnly(bad));
    bad=color; bad.push_back(0); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(3u<<16)|62u,31,6}); assert(!ColorExportsOnly(bad));
    bad=color; bad.insert(bad.end(),{(3u<<16)|16u,1,12}); assert(!ColorExportsOnly(bad));
}
