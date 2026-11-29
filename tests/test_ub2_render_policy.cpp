// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_render_policy.h"
#include <array>
#include <cassert>
using namespace Vulkan::Ub2RenderPolicy;
struct Attachment {
    unsigned image_view=0, image_layout=0, is_clear=0;
    bool has_depth=false, has_stencil=false, depth_clear=false, stencil_clear=false;
};
struct State {
    std::array<Attachment,8> color_attachments{};
    Attachment depth_stencil_attachment{};
    unsigned width=1280,height=720,num_layers=1,num_color_attachments=1;
};
int main() {
    static_assert(RetainBufferReads(true,true,false,false,0));
    static_assert(RetainBufferReads(true,true,false,false,63));
    static_assert(!RetainBufferReads(true,true,false,false,64));
    static_assert(!RetainBufferReads(false,true,false,false,0));
    static_assert(!RetainBufferReads(true,false,false,false,0));
    static_assert(!RetainBufferReads(true,true,true,false,0));
    static_assert(!RetainBufferReads(true,true,false,true,0));
    State a;
    a.color_attachments[0]={1,2,1};
    a.depth_stencil_attachment={3,4,0,true,true,true,false};
    auto b=a; b.color_attachments[0].is_clear=0; b.depth_stencil_attachment.depth_clear=false;
    assert(ContinueAfterClear(a,b));
    assert(!ContinueAfterClear(b,b));
    auto x=b; x.color_attachments[0].is_clear=1; assert(!ContinueAfterClear(a,x));
    x=b; x.color_attachments[0].image_view=5; assert(!ContinueAfterClear(a,x));
    x=b; x.color_attachments[0].image_layout=5; assert(!ContinueAfterClear(a,x));
    x=b; x.width=640; assert(!ContinueAfterClear(a,x));
    x=b; x.num_layers=2; assert(!ContinueAfterClear(a,x));
    x=b; x.num_color_attachments=2; assert(!ContinueAfterClear(a,x));
    x=b; x.depth_stencil_attachment.stencil_clear=true; assert(!ContinueAfterClear(a,x));
    x=b; x.depth_stencil_attachment.has_stencil=false; assert(!ContinueAfterClear(a,x));
    x=b; x.depth_stencil_attachment.image_layout=7; assert(!ContinueAfterClear(a,x));
    static_assert(SkipDepthStore(true,true,true,false,false));
    static_assert(!SkipDepthStore(false,true,true,false,false));
    static_assert(!SkipDepthStore(true,false,true,false,false));
    static_assert(!SkipDepthStore(true,true,false,false,false));
    static_assert(!SkipDepthStore(true,true,true,true,false));
    static_assert(!SkipDepthStore(true,true,true,false,true));
}
