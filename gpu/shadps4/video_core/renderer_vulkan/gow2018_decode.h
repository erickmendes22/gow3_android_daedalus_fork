// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <bit>
#include <cstdint>
#include <initializer_list>
#include <vector>

namespace Gow2018 {
// Emit the input conversion once per context, specializing edge bounds to
// the guest viewport. Binding 0 is the non-filtered packed composite.
// Binding 1 is rgba16f in the guest display's encoded channel order.
inline std::vector<uint32_t> Decode(unsigned width, unsigned height, bool spatial=false, bool guestOnly=false) {
    using W=uint32_t;
    std::vector<W> code{0x07230203,0x00010000,0,0,0};
    auto op=[&](W opcode,std::initializer_list<W> args) {
        code.push_back((W(args.size()+1)<<16)|opcode);
        code.insert(code.end(),args.begin(),args.end());
    };
    op(17,{1}); // Shader
    if (spatial || guestOnly) op(17,{56}); // StorageImageWriteWithoutFormat
    op(11,{1,0x4c534c47,0x6474732e,0x3035342e,0}); // GLSL.std.450
    op(14,{0,1});
    op(15,{5,2,0x6e69616d,0,3,22});
    op(16,{2,17,8,8,1});
    op(71,{3,11,26}); op(71,{22,11,27}); // WorkgroupId, LocalInvocationId
    op(71,{4,34,0}); op(71,{4,33,guestOnly?1u:0u});
    op(71,{5,34,0}); op(71,{5,33,guestOnly?5u:1u}); op(71,{5,25}); // NonReadable
    if (spatial) {
        op(71,{25,34,0}); op(71,{25,33,2}); op(71,{25,25});
    }
    op(19,{6}); op(33,{7,6}); op(20,{8});
    op(21,{9,32,0}); op(22,{10,32});
    op(23,{11,9,3}); op(23,{12,9,2}); op(23,{13,10,4});
    op(25,{14,10,1,0,0,0,1,0}); // texture2D
    op(25,{15,10,1,0,0,0,2,guestOnly?0u:2u}); // guest UNORM or FSR rgba16f
    op(32,{16,1,11}); op(32,{17,0,14}); op(32,{18,0,15});
    op(59,{16,3,1}); op(59,{17,4,0}); op(59,{18,5,0});
    op(43,{9,19,0}); op(43,{9,20,width}); op(43,{9,21,height});
    op(59,{16,22,1}); op(43,{9,23,8}); W next=24;
    if (spatial) {
        op(25,{24,10,1,0,0,0,2,0});
        op(32,{26,0,24});
        op(59,{26,25,0});
        next=27;
    }
    auto literal=[&](float v) {
        W id=next++; op(43,{10,id,std::bit_cast<W>(v)}); return id;
    };
    const W zero=literal(0),one=literal(1),seven=literal(7),two=literal(2);
    const W alpha=literal(3.f/4092),chroma=literal(1023.f/511);
    const W knee=literal(.0031308f),slope=literal(12.92f),gamma=literal(1.f/2.4f);
    const W gain=literal(1.055f),bias=literal(.055f);
    auto emit=[&](W opcode,W type,std::initializer_list<W> args) {
        W id=next++;
        code.insert(code.end(),{(W(args.size()+3)<<16)|opcode,type,id});
        code.insert(code.end(),args.begin(),args.end());
        return id;
    };
    op(54,{6,2,0,7}); op(248,{next++});
    W gid=emit(61,11,{3}),lid=emit(61,11,{22});
    auto axis=[&](W i){W base=emit(132,9,{emit(81,9,{gid,i}),23});return emit(128,9,{base,emit(81,9,{lid,i})});};
    W x=axis(0),y=axis(1);
    // Only host dispatches guarantee ceil(viewport / 8). Keep both
    // guards for a guest dispatch, which may include padding.
    W inside=0,end=0;
    if (guestOnly || width%8) inside=emit(176,8,{x,20});
    if (guestOnly || height%8) {
        W ok=emit(176,8,{y,21});
        inside=inside ? emit(167,8,{inside,ok}) : ok;
    }
    if (inside) {
        W body=next++;
        end=next++;
        op(247,{end,0}); op(250,{inside,body,end}); op(248,{body});
    }
    W coord=emit(80,12,{x,y}),source=emit(61,14,{4});
    W packed=emit(95,13,{source,coord,2,19});
    auto c=[&](W i){return emit(81,10,{packed,i});};
    auto mul=[&](W a,W b){return emit(133,10,{a,b});};
    auto add=[&](W a,W b){return emit(129,10,{a,b});};
    auto sub=[&](W a,W b){return emit(131,10,{a,b});};
    // 12-bit fourth-root luminance split over R10 + A2. Co and Cg
    // are centered on 511 and scaled by twice the decoded luminance.
    W low=mul(c(3),alpha),root=add(c(0),low),sq=mul(root,root);
    W luma=mul(seven,mul(sq,sq)),scale=mul(two,luma);
    W co=mul(scale,sub(mul(c(1),chroma),one));
    W cg=mul(scale,sub(mul(c(2),chroma),one));
    auto limit=[&](W x){return emit(12,10,{1,43,x,zero,one});};
    auto srgb=[&](W t) {
        W small=emit(184,8,{t,knee}),lo=mul(t,slope);
        W hi=sub(mul(gain,emit(12,10,{1,26,t,gamma})),bias);
        return emit(169,10,{small,lo,hi});
    };
    W lr=limit(sub(add(luma,co),cg)), lg=limit(add(luma,cg)), lb=limit(sub(sub(luma,co),cg));
    W r=0,g=0,b=0;
    if (!guestOnly) { r=srgb(lr); g=srgb(lg); b=srgb(lb); }
    if (spatial || guestOnly) {
        // The guest's final pass squares RGB. Keep that contract for the
        // fallback picture without running a second temporal filter.
        auto encode=[&](W x) {
            return emit(12,10,{1,31,x});
        };
        W guest=emit(80,13,{encode(lr),encode(lg),encode(lb),one});
        W history=guestOnly ? emit(61,15,{5}) : emit(61,24,{25});
        op(99,{history,coord,guest});
    }
    if (!guestOnly) {
        W result=emit(80,13,{b,g,r,one});
        W dest=emit(61,15,{5});
        op(99,{dest,coord,result});
    }
    if (end) { op(249,{end}); op(248,{end}); }
    op(253,{}); op(56,{});
    code[3]=next;
    return code;
}
}
