// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <map>
#include <span>
#include <utility>
#include <vector>

namespace Vulkan::Ub2ShaderExact {
using Word=std::uint32_t;
using Digest=std::uint64_t;
struct Result { std::vector<Word> words; unsigned early_sums=0, removed=0; };
struct Instruction { std::size_t at; Word size, op; };
inline Digest Hash(std::span<const Word> code) {
    Digest h=14695981039346656037ull;
    for (Word w:code) { h^=w; h*=1099511628211ull; }
    return h;
}
inline bool Parse(std::span<const Word> code,std::vector<Instruction>& ops) {
    if(code.size()<5 || code[0]!=0x07230203u || !code[3] || code[3]>1000000) return false;
    for(std::size_t at=5;at<code.size();) {
        const Word n=code[at]>>16;
        if(!n || n>code.size()-at) return false;
        ops.push_back({at,n,code[at]&65535u}); at+=n;
    }
    return true;
}
inline void Append(std::vector<Word>& out,std::span<const Word> code,const Instruction& op) {
    out.insert(out.end(),code.begin()+op.at,code.begin()+op.at+op.size);
}
// Exact observed 32-tap RGB accumulation. Move each existing OpFAdd to the
// first position after its original operands; keep the three original chains,
// all texture operations, and every FP decoration (including NoContraction).
inline std::vector<Word> Schedule(std::span<const Word> code,unsigned& moved) {
    std::vector<Instruction> ops;
    if(!Parse(code,ops)) return {};
    std::map<Word,std::size_t> available;
    std::vector<std::vector<std::size_t>> after(ops.size());
    std::vector<bool> remove(ops.size());
    Word block=0, f32=0;
    std::array<Word,3> prev{197,203,209};
    unsigned count=0;
    for(std::size_t i=0;i<ops.size();++i) {
        const auto& op=ops[i]; const Word* p=code.data()+op.at;
        if(op.op==22 && op.size==3 && p[2]==32) f32=p[1];
        if(op.op==248) { if(op.size!=2) return {}; block=p[1]; }
        if(block!=68) continue;
        if(op.op==169 && op.size==6 && p[1]==f32) available[p[2]]=i;
        if(op.op!=129 || op.size!=5 || p[2]<1132 || p[2]>1229) continue;
        if(p[1]!=f32 || count>=93 || p[3]!=prev[count%3]) return {};
        const auto a=available.find(p[3]),b=available.find(p[4]);
        if(a==available.end() || b==available.end()) return {};
        const auto position=std::max(a->second,b->second);
        if(position>=i) return {};
        remove[i]=true; after[position].push_back(i);
        available[p[2]]=position; prev[count%3]=p[2]; ++count;
    }
    if(count!=93 || prev!=std::array<Word,3>{1227,1228,1229}) return {};
    std::vector<Word> out(code.begin(),code.begin()+5); out.reserve(code.size());
    for(std::size_t i=0;i<ops.size();++i) {
        if(!remove[i]) Append(out,code,ops[i]);
        for(const auto j:after[i]) Append(out,code,ops[j]);
    }
    if(out.size()!=code.size()) return {};
    moved=count; return out;
}
inline bool Pure(Word op) {
    switch(op) {
    case 127: case 128: case 129: case 130: case 132: case 133:
    case 166: case 167: case 180: case 182: case 184: case 186: case 188: case 190:
        return true;
    default: return false;
    }
}
// Only these exact operand positions were needed by the audited modules.
// Unknown use, annotation, or literal collision rejects the whole rewrite.
inline bool Use(Word op,Word size,Word i) {
    if(op==127) return size==4 && i==3;
    if(op==169) return size==6 && i>=3 && i<=5;
    // Operand kinds, not arbitrary word substitution: literals in composite
    // indexes, shuffle selectors and memory operands must remain untouched.
    if(op==62) return size>=3 && (i==1 || i==2); // OpStore
    if(op==61) return size>=4 && i==3; // OpLoad
    if(op==65 || op==66) return size>=5 && i>=3; // AccessChain
    if(op==80) return size>=4 && i>=3; // CompositeConstruct
    if(op==81) return size>=5 && i==3; // CompositeExtract
    if(op==82) return size>=6 && (i==3 || i==4); // CompositeInsert
    if(op==79) return size>=6 && (i==3 || i==4); // VectorShuffle
    if(op==245) return size>=5 && i>=3 && ((i-3)%2==0); // Phi values
    if(op==250) return size>=4 && i==1; // BranchConditional
    if(op==254) return size==2 && i==1; // ReturnValue
    if(op==57) return size>=4 && i>=4; // FunctionCall arguments
    return Pure(op) && size==5 && (i==3 || i==4);
}
inline std::vector<Word> Eliminate(std::span<const Word> code,unsigned& removed) {
    std::vector<Instruction> ops;
    if(!Parse(code,ops)) return {};
    std::vector<unsigned char> type(code[3]),dec(code[3]);
    for(const auto& op:ops) {
        const Word* p=code.data()+op.at;
        if((op.op==20 || op.op==21 || op.op==22) && op.size>=2 && p[1]<type.size()) {
            if(op.op==20 && op.size==2) type[p[1]]=1;
            if(op.op==21 && op.size==4 && p[2]==32) type[p[1]]=2;
            if(op.op==22 && op.size==3 && p[2]==32) type[p[1]]=3;
        }
        if(op.op==71 && op.size>=3 && p[1]<dec.size()) {
            if(op.size==3 && p[2]==42) dec[p[1]]|=1; // NoContraction
            else dec[p[1]]|=2;
        }
        if(op.op==73 || op.op==74 || op.op==75 || op.op==332) return {};
    }
    std::map<std::array<Word,5>,Word> seen;
    std::vector<Word> alias(code[3]);
    const auto canonical=[&](Word x){return x<alias.size() && alias[x] ? alias[x] : x;};
    bool in_block=false; unsigned count=0;
    for(const auto& op:ops) {
        const Word* p=code.data()+op.at;
        if(op.op==248) { seen.clear(); in_block=true; }
        if(op.op==56) { seen.clear(); in_block=false; }
        if(!in_block || !Pure(op.op) || op.size!=(op.op==127?4u:5u) ||
            p[1]>=type.size() || !type[p[1]] || p[2]>=dec.size() || (dec[p[2]]&2)) continue;
        // No commutative sorting, reassociation, contraction, or change in
        // declared arithmetic mode. Reuse only an identical dominating op.
        const std::array<Word,5> key{op.op,p[1],canonical(p[3]),op.size==5?canonical(p[4]):0,dec[p[2]]};
        const auto [it,inserted]=seen.emplace(key,p[2]);
        if(!inserted) { alias[p[2]]=it->second; ++count; }
    }
    if(!count) return {};
    for(const auto& op:ops) {
        const Word* p=code.data()+op.at;
        for(Word i=1;i<op.size;++i) {
            if(canonical(p[i])==p[i]) continue;
            if(Pure(op.op) && i==2 && op.size==(op.op==127?4u:5u)) continue;
            if(op.op==71 && op.size==3 && i==1 && p[2]==42) continue;
            if(!Use(op.op,op.size,i)) return {};
        }
    }
    std::vector<Word> out(code.begin(),code.begin()+5);out.reserve(code.size());
    for(const auto& op:ops) {
        const Word* p=code.data()+op.at;
        if(Pure(op.op) && op.size==(op.op==127?4u:5u) && canonical(p[2])!=p[2]) continue;
        if(op.op==71 && op.size==3 && p[2]==42 && canonical(p[1])!=p[1]) continue;
        out.push_back(p[0]);
        for(Word i=1;i<op.size;++i) out.push_back(Use(op.op,op.size,i)?canonical(p[i]):p[i]);
    }
    removed=count; return out;
}
inline Result OptimizeStructural(std::span<const Word> code) {
    Result out;
    out.words = Eliminate(code, out.removed);
    return out;
}
inline Result Optimize(std::span<const Word> code) {
    constexpr Digest post=0xf913a8333576ab43ull;
    // Exact actual variants found in the three 2010831 captures. No game code
    // is shipped. Other regional variants remain unchanged unless identical.
    constexpr std::array<Digest,19> approved{
        post,0x3591c3554c39339aull,0xb3733a4401b5cf10ull,0xcb1e3c7f09e71626ull,
        0xea586a47111570efull,0xdb79d506277dfaf2ull,0x9324315d6d4b9f3eull,
        0x3effd72171aec558ull,0x537e689f2b202d8full,0xcb0e883fc4016bc8ull,
        0xe7bcabba59a8e76dull,0x4b9827617ade8b72ull,0x9296bd82487d8d9full,
        0x67c20620eb7b74d0ull,0xf66a539962a34261ull,0xe63cb6c03d62b11eull,
        0x18b3b8bf57d26894ull,0x57affbf2d2328104ull,0xd9c70559c1b9c130ull};
    const Digest digest=Hash(code);
    if(std::find(approved.begin(),approved.end(),digest)==approved.end()) return {};
    Result out;
    if(digest==post) out.words=Schedule(code,out.early_sums);
    const auto input=out.words.empty()?code:std::span<const Word>{out.words};
    auto reduced=Eliminate(input,out.removed);
    if(!reduced.empty()) out.words=std::move(reduced);
    return out;
}
} // namespace Vulkan::Ub2ShaderExact
