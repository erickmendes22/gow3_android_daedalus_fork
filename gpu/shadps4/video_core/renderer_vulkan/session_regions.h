// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
namespace GowSession {
struct Shape {
    uint32_t width,height,depth,layers,mips,samples,format,aspects;
    bool volume;
    bool operator==(const Shape&) const = default;
};
// Values coincide with Vulkan color, depth and stencil aspect bits.
// Source and destination must be exact, independently owned twins.
template<class Emit>
bool regions(Shape a,Shape b,Emit emit) {
    if(a!=b || !a.width || !a.height || !a.depth || !a.format || !a.layers ||
       !a.mips || a.mips>uint32_t(std::bit_width(std::max({a.width,a.height,a.depth}))) ||
       !std::has_single_bit(a.samples) || a.samples>64 ||
       (a.samples!=1 && (a.volume || a.mips!=1)) ||
       (a.volume ? a.layers!=1 : a.depth!=1) ||
       (a.aspects!=1 && a.aspects!=2 && a.aspects!=4 && a.aspects!=6)) return false;
    for(uint32_t m=0;m<a.mips;m++)
        for(uint32_t bit=1;bit<=4;bit*=2)
            if(a.aspects&bit) emit(bit,m,a.layers,std::max(1u,a.width>>m),
                                   std::max(1u,a.height>>m),std::max(1u,a.depth>>m));
    return true;
}
}
