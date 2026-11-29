// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "video_core/renderer_vulkan/ub2_vrs_policy.h"
namespace Vulkan::Ub2Shader {
using Word = std::uint32_t;
constexpr bool HotShader(std::uint64_t hash) noexcept {
    switch (hash) {
    case 0x387af57ea3a4414cULL: case 0x387af57e188dc0f7ULL:
    case 0x5b850c78a3a4414cULL: case 0x5b850c782703b838ULL:
    case 0x29966d1b47a9adb1ULL: case 0x29966d1be34790b4ULL:
    case 0xe05348402abf2a24ULL: case 0xe05348407be71dfaULL:
    case 0x782d705b3a537165ULL: case 0x782d705bc1c01219ULL: return true;
    default: return false;
    }
}
struct Result { std::vector<Word> words; unsigned duplicates{}; };
inline bool ValidInstructions(std::span<const Word> code) {
    if (code.size()<5 || code[0]!=0x07230203u || !code[3]) return false;
    for (std::size_t i=5;i<code.size();) {
        const auto n=code[i]>>16;
        if (!n || n>code.size()-i) return false;
        i+=n;
    }
    return true;
}
// Pure SSA computations only. No loads, samples, derivatives, subgroup,
// memory or extended operations. Identical operands in the same block;
// no reassociation, contraction, precision change, or control-flow motion.
constexpr bool Pure(Word op) noexcept {
    return (op>=79 && op<=82) || op==124 ||
           (op>=126 && op<=133) || (op>=142 && op<=148) ||
           (op>=164 && op<=179) || (op>=194 && op<=205);
}
inline Result Optimize(std::span<const Word> code) {
    if (!ValidInstructions(code)) return {};
    std::unordered_set<Word> decorated;
    for (std::size_t i=5;i<code.size();) {
        auto n=code[i]>>16, op=code[i]&0xffff;
        // Group/ID decorations and extension decorations: fail closed.
        if ((op>=73 && op<=75) || op==332 || op==5632 || op==5633)
            return {};
        if (op==71 && n>=3) decorated.insert(code[i+1]);
        i+=n;
    }
    Result result;
    result.words.reserve(code.size());
    result.words.insert(result.words.end(),code.begin(),code.begin()+5);
    std::unordered_multimap<std::uint64_t,std::size_t> seen;
    bool block=false;
    for (std::size_t i=5;i<code.size();) {
        const auto n=code[i]>>16, op=code[i]&0xffff;
        if (op==248) { seen.clear(); block=true; }
        if (op==56) { seen.clear(); block=false; }
        bool replaced=false;
        if (block && Pure(op) && n>=4 && !decorated.contains(code[i+2])) {
            std::uint64_t key=std::uint64_t(code[i])<<32 | code[i+1];
            for (std::size_t k=3;k<n;++k)
                key=(key^code[i+k])*0x9e3779b97f4a7c15ULL;
            const auto [first,last]=seen.equal_range(key);
            for (auto it=first;it!=last;++it) {
                const auto p=it->second;
                if (code[p]==code[i] && code[p+1]==code[i+1] &&
                    std::equal(code.begin()+p+3,code.begin()+p+n,code.begin()+i+3)) {
                    // Preserve every original SSA ID and all its downstream
                    // uses. The driver lowers OpCopyObject to an SSA alias.
                    result.words.insert(result.words.end(),
                        {(4u<<16)|83u,code[i+1],code[i+2],code[p+2]});
                    ++result.duplicates;
                    replaced=true;
                    break;
                }
            }
            if (!replaced) seen.emplace(key,i);
        }
        if (!replaced)
            result.words.insert(result.words.end(),code.begin()+i,code.begin()+i+n);
        i+=n;
    }
    if (!result.duplicates) result.words.clear();
    return result;
}
// Build an early-tests variant only for the actual verified fragment module.
// The pipeline must separately reject multisample, blending, storage writes,
// DMA, and any nonstandard coverage. Unknown extensions fail closed.
inline std::vector<Word> EarlyVariant(std::span<const Word> code) {
    if (!ValidInstructions(code)) return {};
    const auto cls=Ub2Vrs::Classify(code);
    if (cls!=Ub2Vrs::FragmentClass::Color && cls!=Ub2Vrs::FragmentClass::Position)
        return {};
    std::unordered_map<Word,Word> ptr_types, ptr_storage;
    Word entry=0, glsl=0;
    std::size_t mode_end=0;
    for (std::size_t i=5;i<code.size();) {
        auto n=code[i]>>16, op=code[i]&0xffff;
        if (op==15) {
            if (n<4 || entry || code[i+1]!=4) return {};
            entry=code[i+2]; mode_end=i+n;
        } else if (op==16) {
            if (n<3 || code[i+1]!=entry) return {};
            const auto mode=code[i+2];
            if (mode==9) return {}; // already enabled
            if (mode!=6 && mode!=7 && mode!=8 && !(mode>=4459 && mode<=4463))
                return {};
            mode_end=i+n;
        } else if (op==11) {
            // Only GLSL.std.450 ext instructions are understood.
            if (n==6 && code[i+2]==0x4c534c47 && code[i+3]==0x6474732e &&
                code[i+4]==0x3035342e && code[i+5]==0) glsl=code[i+1];
            else return {};
        } else if (op==12) {
            if (n<5 || !glsl || code[i+3]!=glsl || !code[i+4] || code[i+4]>81 ||
                code[i+4]==35 || code[i+4]==51 || (code[i+4]>=76 && code[i+4]<=78))
                return {};
        } else if (op==32) {
            if (n!=4) return {};
            ptr_types.emplace(code[i+1],code[i+2]);
        } else if (op==59 || op==65 || op==66 || op==67 || op==70) {
            if (n<4) return {};
            const auto p=ptr_types.find(code[i+1]);
            if (p==ptr_types.end()) return {};
            ptr_storage.emplace(code[i+2],p->second);
        } else if (op==62) {
            if (n!=3) return {};
            const auto p=ptr_storage.find(code[i+1]);
            // Output, Private, Function only.
            if (p==ptr_storage.end() || (p->second!=3 && p->second!=6 && p->second!=7))
                return {};
        } else if ((op==71 || op==72) && n>=(op==71?4u:5u)) {
            const auto at=op==71?2u:3u;
            if (code[i+at]==11) {
                const auto builtin=code[i+at+1];
                // FragCoord, PointCoord, FrontFacing only.
                if (builtin!=15 && builtin!=16 && builtin!=17) return {};
            }
        } else if ((op>=73 && op<=75) || op==57 || op==60 || op==63 || op==64 ||
                   (op>=218 && op<=242) || op==252 ||
                   (op>255 && op!=317 && op!=330)) return {};
        i+=n;
    }
    if (!entry || !mode_end) return {};
    std::vector<Word> out;
    out.reserve(code.size()+3);
    out.insert(out.end(),code.begin(),code.begin()+mode_end);
    out.insert(out.end(),{(3u<<16)|16u,entry,9u});
    out.insert(out.end(),code.begin()+mode_end,code.end());
    return out;
}
constexpr bool CanEarlyPipeline(bool qualified, bool depth, bool single_sample,
    bool sample_shading, bool alpha_coverage, bool alpha_one, bool blended,
    bool writes_or_dma) noexcept {
    return qualified && depth && single_sample && !sample_shading &&
        !alpha_coverage && !alpha_one && !blended && !writes_or_dma;
}
} // namespace Vulkan::Ub2Shader
