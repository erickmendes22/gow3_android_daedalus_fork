#include "video_core/buffer_cache/mali_inline_upload_policy.h"
#include <cassert>
#include <array>
#include <cstdint>
#include <cstdio>
using VideoCore::MaliInlineUpload::Eligible;
int main() {
    assert(Eligible(true,1,1) && Eligible(true,16384,16));
    assert(!Eligible(false,64,1) && !Eligible(true,0,1));
    assert(!Eligible(true,16385,1) && !Eligible(true,64,17));
    assert(!Eligible(true,64,0));
    unsigned inline_count=0, deferred_count=0;
    for (unsigned bytes=1;bytes<=32768;++bytes)
        for(unsigned regions=1;regions<=32;++regions)
            (Eligible(true,bytes,regions)?inline_count:deferred_count)++;
    assert(inline_count==16384*16 && inline_count+deferred_count==32768*32);
    std::printf("PASS bounded host upload policy: %u eligible and %u deferred cases\n",inline_count,deferred_count);
}
