// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_shader_policy.h"
#include <cassert>
using namespace Vulkan::Ub2Shader;
int main() {
    static_assert(HotShader(0x387af57e188dc0f7ULL));
    static_assert(!HotShader(0));
    std::vector<Word> v{0x07230203,0x00010000,0,32,0,
        (5u<<16)|15u,4,1,0x6e69616d,0,(3u<<16)|16u,1,7,
        (2u<<16)|248u,2,
        (5u<<16)|128u,3,4,5,6,
        (5u<<16)|128u,3,7,5,6,
        (5u<<16)|128u,3,8,6,5,
        (2u<<16)|248u,9,(5u<<16)|128u,3,10,5,6};
    auto a=Optimize(v);
    assert(a.duplicates==1 && a.words.size()==v.size()-1);
    bool found=false;
    for (std::size_t i=5;i<a.words.size();i+=a.words[i]>>16)
        if ((a.words[i]&0xffff)==83) {
            assert(a.words[i+1]==3 && a.words[i+2]==7 && a.words[i+3]==4);
            found=true;
        }
    assert(found);
    auto d=v; d.insert(d.begin()+13,{(3u<<16)|71u,7,0});
    assert(Optimize(d).duplicates==0);
    d=v; d.push_back(0); assert(Optimize(d).words.empty());
    auto early=EarlyVariant(v); assert(early.size()==v.size()+3);
    d=v; d.push_back((1u<<16)|252u); assert(EarlyVariant(d).empty());
    d=v; d.insert(d.end(),{(3u<<16)|62u,12,13}); assert(EarlyVariant(d).empty());
    d=v; d.insert(d.end(),{(4u<<16)|71u,12,11,22}); assert(EarlyVariant(d).empty());
    d=v; d.insert(d.end(),{(4u<<16)|32u,11,12,3,(4u<<16)|59u,11,12,12,
                         (3u<<16)|62u,12,13}); assert(EarlyVariant(d).empty());
    static_assert(CanEarlyPipeline(true,true,true,false,false,false,false,false));
    static_assert(!CanEarlyPipeline(true,true,true,false,true,false,false,false));
    static_assert(!CanEarlyPipeline(true,true,true,false,false,false,false,true));
}
