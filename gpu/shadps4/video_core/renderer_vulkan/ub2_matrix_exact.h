// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include "ub2_matrix_recipes.h"
#include "ub2_color_recipes.h"
#include <algorithm>
#include <array>
#include <initializer_list>
#include <limits>
#include <vector>

namespace Vulkan::Ub2Matrix {
using Word=std::uint32_t;
using Digest=std::uint64_t;
struct Guard { unsigned binding,push_index; };
struct Candidate { std::vector<Word> words; std::vector<Guard> guards; unsigned groups=0; };
inline Digest Hash(std::span<const Word> code) {
    Digest h=14695981039346656037ull;
    for(Word w:code) {h^=w;h*=1099511628211ull;}
    return h;
}
struct Inst { size_t offset; unsigned count,op; };
inline bool Parse(std::span<const Word> code,std::vector<Inst>& instructions) {
    if(code.size()<5||code[0]!=0x07230203u||code[3]==0||code[3]>1000000)return false;
    for(size_t i=5;i<code.size();) {
        const unsigned n=code[i]>>16;
        if(!n||n>code.size()-i)return false;
        instructions.push_back({i,n,code[i]&65535u});i+=n;
    }
    return true;
}
inline void Emit(std::vector<Word>& out,Word op,std::initializer_list<Word> args) {
    out.push_back((Word(args.size()+1)<<16)|op);out.insert(out.end(),args);
}
// Identical algorithm also used by the synthetic CI SPIR-V fixture.
inline Candidate RewriteRecipe(std::span<const Word> code,const Recipe& r) {
    if(code.size()<5||Hash(code)!=r.input||code.size()!=r.in_words||code[3]!=r.bound)return {};
    std::vector<Inst> ops;
    if(!Parse(code,ops))return {};
    const auto arg=[&](size_t i,unsigned j){return code[ops[i].offset+1+j];};
    const auto shape=[&](size_t i,unsigned op,unsigned n){return i<ops.size()&&ops[i].op==op&&ops[i].count==n;};
    const auto append=[&](std::vector<Word>& out,size_t i){const auto x=ops[i];out.insert(out.end(),code.begin()+x.offset,code.begin()+x.offset+x.count);};
    if(!shape(r.first_type,19,2)||!shape(r.first_var,59,4))return {};
    Candidate c;
    c.words.assign(code.begin(),code.begin()+5);c.words.reserve(r.out_words);
    c.words[3]=r.bound+4+3*unsigned(r.groups.size());
    const Word arr=r.bound,st=arr+1,ptr_st=arr+2,ptr_vec=arr+3;
    for(const auto& v:r.vars){if(!shape(v.instruction,59,4)||arg(v.instruction,2)!=12)return {};c.guards.push_back({v.binding,v.push_index});}
    for(size_t i=0;i<ops.size();) {
        if(i==r.first_type){Emit(c.words,71,{arr,6,16});Emit(c.words,71,{st,2});Emit(c.words,72,{st,0,35,0});}
        if(i==r.first_var){Emit(c.words,29,{arr,r.vec});Emit(c.words,30,{st,arr});Emit(c.words,32,{ptr_st,12,st});Emit(c.words,32,{ptr_vec,12,r.vec});}
        const auto g=std::find_if(r.groups.begin(),r.groups.end(),[&](const Group& x){return x.instruction==i;});
        if(g!=r.groups.end()) {
            if(!shape(i,65,6)||!shape(i+1,61,4)||!shape(i+2,128,5)||!shape(i+3,65,6)||!shape(i+4,61,4)||!shape(i+5,128,5)||!shape(i+6,65,6)||!shape(i+7,61,4))return {};
            const Word row=r.bound+g->new_id_offset,ptr=row+1,load=row+2;
            if(row<r.bound+4||load>=c.words[3]||arg(i+1,0)!=r.f32||arg(i+4,0)!=r.f32||arg(i+7,0)!=r.f32)return {};
            Emit(c.words,194,{r.u32,row,arg(i,4),r.c2});
            Emit(c.words,65,{ptr_vec,ptr,arg(i,2),arg(i,3),row});
            Emit(c.words,61,{r.vec,load,ptr});
            Emit(c.words,81,{r.f32,arg(i+1,1),load,0});
            Emit(c.words,81,{r.f32,arg(i+4,1),load,1});
            Emit(c.words,81,{r.f32,arg(i+7,1),load,2});
            if(g->keep&1)append(c.words,i+2);
            if(g->keep&2)append(c.words,i+5);
            i+=8;++c.groups;continue;
        }
        const auto v=std::find_if(r.vars.begin(),r.vars.end(),[&](const Var& x){return x.instruction==i;});
        if(v!=r.vars.end())Emit(c.words,59,{ptr_st,arg(i,1),arg(i,2)});
        else append(c.words,i);
        ++i;
    }
    if(c.groups!=r.groups.size()||c.words.size()!=r.out_words||Hash(c.words)!=r.output)return {};
    return c;
}
inline Candidate Rewrite(std::span<const Word> code) {
    if(code.size()<5)return {};
    const auto h=Hash(code);
    const auto it=std::find_if(std::begin(recipes),std::end(recipes),[&](const Recipe& r){return r.input==h&&r.in_words==code.size()&&r.bound==code[3];});
    if(it==std::end(recipes))return {};
    return RewriteRecipe(code,*it);
}
constexpr bool SafeRange(bool buffer,bool storage,std::uint64_t offset,std::uint64_t range,unsigned adjust) {
    return buffer&&storage&&range!=std::numeric_limits<std::uint64_t>::max()&&range>=16&&
        (offset&15)==0&&(range&15)==0&&(adjust&15)==0&&adjust<range&&
        offset<=std::numeric_limits<std::uint64_t>::max()-range;
}
struct ColorResult { std::vector<Word> words; unsigned removed=0; };
inline ColorResult ColorExact(std::span<const Word> code) {
    const auto h=Hash(code);
    const auto r=std::find_if(std::begin(color_recipes),std::end(color_recipes),[&](const ColorRecipe& x){return x.input==h&&x.in_words==code.size();});
    if(r==std::end(color_recipes))return {};
    std::vector<Inst> ops;if(!Parse(code,ops))return {};
    ColorResult result;auto& out=result.words;
    out.assign(code.begin(),code.begin()+5);out.reserve(r->out_words);
    size_t edits=0;
    for(size_t i=0;i<ops.size();++i){
        if(std::binary_search(r->remove.begin(),r->remove.end(),unsigned(i)))continue;
        const auto x=ops[i];const auto start=out.size();
        out.insert(out.end(),code.begin()+x.offset,code.begin()+x.offset+x.count);
        while(edits<r->edits.size()&&r->edits[edits].instruction==i){
            const auto& e=r->edits[edits++];
            if(e.operand+1>=x.count||e.value>=code[3])return {};
            out[start+1+e.operand]=e.value;
        }
    }
    if(edits!=r->edits.size()||out.size()!=r->out_words||Hash(out)!=r->output)return {};
    result.removed=r->removed_ops;return result;
}
inline std::vector<Word> DepthResolve(std::span<const Word> code) {
    if(code.size()!=1092||Hash(code)!=0x39ccca086c3a8ca3ull)return {};
    std::vector<Inst> ops;if(!Parse(code,ops)||ops.size()!=246)return {};
    std::vector<Word> out(code.begin(),code.begin()+5);
    for(size_t i=0;i<ops.size();++i){
        if(i==192||i==193||i==209||i==210||i==211||i==231)continue;
        const auto x=ops[i];const auto start=out.size();out.insert(out.end(),code.begin()+x.offset,code.begin()+x.offset+x.count);
        if(i==194)out[start+3]=77;
        if(i==212)out[start+4]=104;
        if(i==213){out[start+3]=103;out[start+4]=102;}
        if(i==232)out[start+6]=134;
    }
    if(Hash(out)!=0xaa7901a8bba4a792ull)return {};
    return out;
}
} // namespace Vulkan::Ub2Matrix
