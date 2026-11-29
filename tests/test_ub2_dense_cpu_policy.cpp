// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/buffer_cache/ub2_dense_cpu_policy.h"
#include <array>
#include <cassert>
#include <cstdint>
#include <random>
#include <unordered_map>
#include <utility>
#include <cstdio>
using VideoCore::Ub2DenseCpu::TouchMemo;
int main() {
    TouchMemo memo;
    alignas(16) std::array<std::array<unsigned char,16>,16> arenas{};
    using Value=std::pair<std::uint64_t,std::uint64_t>;
    std::unordered_map<const void*,Value> reference, optimized;
    std::mt19937 rng(835);
    unsigned saved=0;
    std::uint64_t epoch=1,tick=1;
    for (unsigned i=0;i<100000;++i) {
        auto p=static_cast<const void*>(arenas[rng()%16].data());
        if (i%113==0) { reference.erase(p); optimized.erase(p); memo.Forget(p); }
        else {
            if (i%97==0) ++epoch;
            if (i%31==0) ++tick;
            reference[p]={epoch,tick};
            if (memo.ShouldTouch(p,epoch,tick)) optimized[p]={epoch,tick};
            else ++saved;
        }
        assert(reference==optimized);
    }
    assert(saved>0);
    std::printf("100000 arena events: %u redundant map updates skipped\n",saved);
}
