// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <span>

namespace Vulkan::Ub2ShaderCost {
// Static counts in the submitted SPIR-V module, NOT dynamic GPU instruction
// counts, register allocation, invocation counts, or timing estimates.
// No modification of the shader, floating-point mode, or sample count.
struct Summary {
    bool valid = false;
    std::uint32_t words=0, instructions=0, loads=0, stores=0, access_chains=0;
    std::uint32_t image_ops=0, sampling=0, arithmetic=0, ext_inst=0;
    std::uint32_t branches=0, loops=0, calls=0, derivatives=0, atomics=0;
    std::uint32_t kills=0, subgroup=0, early_tests=0, depth_replace=0;
    std::uint64_t digest=14695981039346656037ull;
};
inline Summary Analyze(std::span<const std::uint32_t> code) {
    Summary out;
    if (code.size()<5 || code[0]!=0x07230203u || code.size()>0xffffffffull) return out;
    out.words=static_cast<std::uint32_t>(code.size());
    for (const auto word:code) {
        out.digest ^= word;
        out.digest *= 1099511628211ull;
    }
    for (std::size_t i=5;i<code.size();) {
        const auto n=code[i]>>16, op=code[i]&0xffffu;
        if (!n || n>code.size()-i) return out;
        ++out.instructions;
        out.loads+=op==61;
        out.stores+=op==62;
        out.access_chains+=op==65 || op==66 || op==67 || op==70;
        out.image_ops+=(op>=86 && op<=107) || (op>=305 && op<=320);
        out.sampling+=(op>=87 && op<=97) || (op>=305 && op<=315);
        out.arithmetic+=op>=109 && op<=205;
        out.ext_inst+=op==12;
        out.branches+=op==249 || op==250 || op==251;
        out.loops+=op==246;
        out.calls+=op==57;
        out.derivatives+=op>=207 && op<=215;
        out.atomics+=op>=227 && op<=242;
        out.kills+=op==252 || op==4416 || op==5380;
        out.subgroup+=op>=333 && op<=366;
        if (op==16 && n>=3) {
            out.early_tests+=code[i+2]==9;
            out.depth_replace+=code[i+2]==12;
        }
        i+=n;
    }
    out.valid=true;
    return out;
}
} // namespace Vulkan::Ub2ShaderCost
