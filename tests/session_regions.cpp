// SPDX-License-Identifier: GPL-2.0-or-later
#include "../gpu/shadps4/video_core/renderer_vulkan/session_regions.h"
#include <cassert>
#include <cstdio>
using namespace GowSession;
int main(){
    unsigned count=0;
    for(auto mask:{1u,2u,4u,6u}) for(unsigned levels=1;levels<=11;levels++)
    for(unsigned layers:{1u,2u,6u}) {
        Shape s{1280,720,1,layers,levels,1,37,mask,false};
        uint32_t seen[11]{};
        auto test=[&](unsigned bit,unsigned m,unsigned n,unsigned w,unsigned h,unsigned d) {
            assert(m<levels && n==layers && d==1 && !(seen[m]&bit));
            assert(w==1280u>>m && h==std::max(1u,720u>>m));
            seen[m]|=bit; ++count;
        };
        assert(regions(s,s,test));
        for(unsigned i=0;i<levels;i++) assert(seen[i]==mask);
        auto other=s; other.samples=4;
        assert(!regions(s,other,test));
        other=s; ++other.format; assert(!regions(s,other,test));
    }
    Shape v{7,8,15,1,4,1,44,1,true};
    assert(regions(v,v,[](auto,auto m,auto,auto,auto,auto d){assert(d==(15u>>m));}));
    v.layers=2; assert(!regions(v,v,[](auto...){assert(false);}));
    Shape ds{1280,720,1,1,1,4,130,6,false};
    unsigned bits=0;
    assert(regions(ds,ds,[&](unsigned bit,auto...){bits|=bit;}));
    assert(bits==6);
    printf("PASS: %u planned regions plus 3D and MSAA checks (no Vulkan device)\n",count);
}
