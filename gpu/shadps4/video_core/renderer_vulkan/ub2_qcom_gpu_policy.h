// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <cstdint>
#include <span>
#include <string_view>
#include <unordered_map>

namespace Vulkan::Ub2QcomGpu {
constexpr bool Qualified(bool aot, bool proprietary, bool sparse, bool low_memory,
                         bool dense_override, std::string_view model) {
    return aot && proprietary && sparse && !low_memory && !dense_override &&
        (model.find("Adreno (TM) 8") != std::string_view::npos ||
         model.find("Adreno 8") != std::string_view::npos);
}
// Mesa's driver ID must be explicitly checked by the caller. Keep the
// A6xx, dense arena, low-memory and pipelined-draw paths out of this tier.
constexpr bool TurnipQualified(bool aot, bool turnip, bool sparse, bool low_memory,
                               bool dense_override, std::string_view model) {
    const bool family = model.find("Adreno (TM) 7") != std::string_view::npos ||
                        model.find("Adreno 7") != std::string_view::npos ||
                        model.find("Adreno (TM) 8") != std::string_view::npos ||
                        model.find("Adreno 8") != std::string_view::npos;
    return aot && turnip && sparse && !low_memory && !dense_override && family;
}
// The two callers' driver flags come from VkPhysicalDeviceDriverProperties.
// Do not use this gate for proprietary-only UBO layouts or memory policy.
constexpr bool PortableQualified(bool aot, bool proprietary, bool turnip, bool sparse,
                                 bool low_memory, bool dense_override, std::string_view model) {
    return Qualified(aot, proprietary, sparse, low_memory, dense_override, model) ||
           TurnipQualified(aot, turnip, sparse, low_memory, dense_override, model);
}
// Dense A6xx: only command-state caches; never qualify sparse allocations,
 // proprietary layouts, or shader variants through this gate.
constexpr bool DenseCpuQualified(bool aot, bool turnip, bool sparse, bool pipelined,
                                 std::string_view model) {
    return aot && turnip && !sparse && !pipelined &&
        (model.find("Adreno (TM) 6") != std::string_view::npos ||
         model.find("Adreno 6") != std::string_view::npos);
}
// Level 3 has its own disk cache namespace. Levels 1/2 retain the old Turnip path.
constexpr unsigned UniformLevel(bool qualified, bool standard_layout, bool enabled,
                                unsigned max_range, unsigned slots) {
    return qualified && standard_layout && enabled && max_range >= 4096 && slots > 0 ? 3 : 0;
}
constexpr unsigned UniformRange(unsigned level, unsigned limit) {
    return level ? std::min(limit, level == 3 ? 16384u : 65536u) : 0;
}
constexpr bool DepthOnlyPipeline(bool qualified, bool has_depth, bool has_color,
                                 bool compatible_samples, bool coverage, bool motion,
                                 bool side_effects, bool proven_module) {
    return qualified && has_depth && !has_color && compatible_samples && !coverage &&
           !motion && !side_effects && proven_module;
}
inline bool EqualsString(std::span<const std::uint32_t> words, std::string_view s) {
    if (words.size() != (s.size()+4)/4) return false;
    for (std::size_t i=0;i<words.size()*4;++i) {
        const unsigned char value = (words[i/4] >> ((i%4)*8)) & 255u;
        if (value != (i<s.size() ? static_cast<unsigned char>(s[i]) : 0)) return false;
    }
    return true;
}
constexpr bool PureCapability(std::uint32_t cap) {
    switch (cap) {
    case 0: case 1: case 9: case 10: case 11: case 22: case 25:
    case 39: case 42: case 43: case 44: case 45: case 46: case 47:
    case 48: case 49: case 50: case 51:
    // Mandatory storage-width declarations are not actual memory stores.
    case 4433: case 4448:
    case 4427: // DrawParameters
    case 4464: case 4465: case 4466: case 4467: case 4468:
        return true;
    default: return false;
    }
}
constexpr bool LocalStore(std::uint32_t storage) {
    return storage == 3 || storage == 6 || storage == 7; // Output, Private, Function
}
// A depth-only draw may omit its fragment program only when the *actual*
// SPIR-V module proves that it cannot change coverage, depth or stencil, or
// perform external writes. Unknown instructions/extensions fail closed.
inline bool ColorExportsOnly(std::span<const std::uint32_t> code,bool allow_vertex=false) {
    if (code.size()<5 || code[0]!=0x07230203u || !code[3]) return false;
    std::unordered_map<std::uint32_t,std::uint32_t> types, pointers;
    std::uint32_t entry=0, glsl=0;
    bool vertex=false;
    for (std::size_t i=5;i<code.size();) {
        const std::uint32_t n=code[i]>>16, op=code[i]&0xffff;
        if (!n || n>code.size()-i) return false;
        switch (op) {
        case 10: // OpExtension: only semantics-neutral float/integer declarations.
            if (!EqualsString(code.subspan(i+1,n-1),"SPV_KHR_float_controls") &&
                !EqualsString(code.subspan(i+1,n-1),"SPV_KHR_no_integer_wrap_decoration") &&
                !EqualsString(code.subspan(i+1,n-1),"SPV_KHR_16bit_storage") &&
                !EqualsString(code.subspan(i+1,n-1),"SPV_KHR_8bit_storage") &&
                !EqualsString(code.subspan(i+1,n-1),"SPV_KHR_storage_buffer_storage_class") &&
                !EqualsString(code.subspan(i+1,n-1),"SPV_KHR_shader_draw_parameters"))
                return false;
            break;
        case 11:
            if (n<3 || glsl || !EqualsString(code.subspan(i+2,n-2),"GLSL.std.450")) return false;
            glsl=code[i+1]; break;
        case 12: // GLSL.std.450, excluding pointer-output and interpolation instructions.
            if (n<5 || !glsl || code[i+3]!=glsl || code[i+4]<1 || code[i+4]>81 ||
                code[i+4]==35 || code[i+4]==51 || (code[i+4]>=76 && code[i+4]<=78))
                return false;
            break;
        case 14: // Logical addressing, GLSL450 memory model.
            if (n!=3 || code[i+1]!=0 || code[i+2]!=1) return false;
            break;
        case 15:
            if (n<4 || entry || !code[i+2] ||
                (code[i+1]!=4 && !(allow_vertex && code[i+1]==0))) return false;
            vertex=code[i+1]==0;
            entry=code[i+2]; break;
        case 16: {
            if (n<3 || !entry || code[i+1]!=entry) return false;
            const auto mode=code[i+2];
            if (mode!=6 && mode!=7 && mode!=8 && mode!=9 &&
                !(mode>=4459 && mode<=4463)) return false;
            break;
        }
        case 17:
            if (n!=2 || !PureCapability(code[i+1])) return false;
            break;
        case 32:
            if (n!=4) return false;
            types.emplace(code[i+1],code[i+2]); break;
        case 59: case 65: case 66: case 67: case 70: {
            if (n<4) return false;
            const auto t=types.find(code[i+1]);
            if (t==types.end() || (op==59 && code[i+3]!=t->second)) return false;
            if (op!=59) {
                const auto b=pointers.find(code[i+3]);
                if (b==pointers.end() || b->second!=t->second) return false;
            }
            pointers.emplace(code[i+2],t->second); break;
        }
        case 61: // OpLoad: no volatile or availability/visibility operands.
            if (n!=4 && !(n==6 && code[i+4]==2)) return false;
            break;
        case 62: {
            if (n!=3 && !(n==5 && code[i+3]==2)) return false;
            const auto p=pointers.find(code[i+1]);
            if (p==pointers.end() || !LocalStore(p->second)) return false;
            break;
        }
        case 71: case 72: {
            const unsigned at=op==71 ? 2 : 3;
            if (n<=at) return false;
            const auto d=code[i+at];
            if (d==21 || d==23 || d==17) return false;
            if (d==11) {
                // Only fragment input builtins. Reject every output builtin,
                // including FragDepth, SampleMask and stencil reference.
                if (n<=at+1) return false;
                const auto builtin=code[i+at+1];
                if (vertex) {
                    if (!(builtin<=6 || builtin==42 || builtin==43 ||
                          (builtin>=4424 && builtin<=4426))) return false;
                } else if (builtin<15 || builtin>17) return false;
            }
            break;
        }
        default:
            // Declarations, pure calculations, texture sampling, derivatives,
            // structured control flow. Deliberately exclude storage images,
            // atomics, barriers, calls, kill/demote and all unknown extensions.
            if (!(op<=8 || (op>=19 && op<=31) || (op>=33 && op<=39) ||
                  (op>=41 && op<=52) || op==54 || op==55 || op==56 || op==57 ||
                  (op>=77 && op<=84) || (op>=86 && op<=97) ||
                  (op>=100 && op<=107) || (op>=109 && op<=124) ||
                  (op>=126 && op<=205) || (op>=207 && op<=215) ||
                  (op>=245 && op<=251) || (op>=253 && op<=255) ||
                  op==317 || op==330)) return false;
        }
        i+=n;
    }
    return entry!=0;
}
// Every instruction is scanned, including called functions. Retain wave64
// if a module has subgroup-dependent operations, unknown extensions,
// external stores or coverage changes.
inline bool IndependentGraphicsWave(std::span<const std::uint32_t> code) {
    return ColorExportsOnly(code,true);
}
} // namespace Vulkan::Ub2QcomGpu
