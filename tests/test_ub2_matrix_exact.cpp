// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_matrix_exact.h"
#include <cassert>
#include <fstream>
#include <random>
#include <iostream>
using namespace Vulkan::Ub2Matrix;
static void Save(const char* name,const std::vector<Word>& words) {
    std::ofstream f(name,std::ios::binary);
    f.write(reinterpret_cast<const char*>(words.data()),words.size()*sizeof(Word));
    assert(f.good());
}
int main(int argc,char** argv){
    assert(SafeRange(true,true,0,16,0));assert(SafeRange(true,true,256,128,16));
    assert(!SafeRange(false,true,0,16,0));assert(!SafeRange(true,false,0,16,0));
    assert(!SafeRange(true,true,4,64,0));assert(!SafeRange(true,true,0,64,4));
    assert(!SafeRange(true,true,0,60,0));assert(!SafeRange(true,true,0,64,64));
    assert(!SafeRange(true,true,0,~std::uint64_t{0},0));
    assert(!SafeRange(true,true,~std::uint64_t{15},16,0));
    std::mt19937_64 rng(2010834);
    for(unsigned i=0;i<200000;++i){
        const Word index=Word(rng())&~3u;
        const auto range=16*(1+rng()%100000),adjust=16*(rng()%16);
        if(!SafeRange(true,true,0,range,adjust))continue;
        assert(std::uint64_t(index)*4==std::uint64_t(index>>2)*16);
        assert((std::uint64_t(index)+2)*4==std::uint64_t(index>>2)*16+8);
        assert((std::uint64_t(index)*4+4<=range)==((std::uint64_t(index)+2)*4+4<=range));
    }
    std::vector<Word> unknown{0x07230203,0x10000,0,1,0};
    assert(Rewrite(unknown).words.empty());assert(DepthResolve(unknown).empty());assert(ColorExact(unknown).words.empty());
    // Synthetic, valid SPIR-V 1.3 compute module with the same scalar SSBO
    // structure and load triplet as the observed vertex modules. No game code.
    std::vector<Word> w{0x07230203,0x00010300,0,40,0};
    auto add=[&](Word op,std::initializer_list<Word> a){Emit(w,op,a);};
    unsigned n=0;auto inst=[&](Word op,std::initializer_list<Word> a){add(op,a);return n++;};
    inst(17,{1}); inst(14,{0,1}); inst(15,{5,20,0x6e69616d,0}); inst(16,{20,17,1,1,1});
    inst(71,{6,6,4});inst(71,{7,2});inst(72,{7,0,35,0});inst(71,{17,34,0});inst(71,{17,33,0});inst(71,{17,24});
    const unsigned first_type=inst(19,{1});
    inst(21,{2,32,0});inst(22,{3,32});inst(23,{4,3,3});inst(33,{5,1});inst(29,{6,3});inst(30,{7,6});
    inst(32,{8,12,7});inst(32,{9,12,3});inst(43,{2,10,0});inst(43,{2,11,1});inst(43,{2,12,2});
    const unsigned first_var=inst(59,{8,17,12});
    inst(54,{1,20,0,5});inst(248,{21});
    const unsigned group=inst(65,{9,22,17,10,10});
    inst(61,{3,23,22});inst(128,{2,24,10,11});inst(65,{9,25,17,10,24});inst(61,{3,26,25});
    inst(128,{2,27,10,12});inst(65,{9,28,17,10,27});inst(61,{3,29,28});
    inst(253,{});inst(56,{});
    // Independently construct expected module from the synthetic fixture.
    std::vector<Word> expected(w.begin(),w.begin()+5);expected[3]=47;
    std::vector<Inst> ops;assert(Parse(w,ops));
    for(unsigned i=0;i<ops.size();) {
        if(i==first_type){Emit(expected,71,{40,6,16});Emit(expected,71,{41,2});Emit(expected,72,{41,0,35,0});}
        if(i==first_var){Emit(expected,29,{40,4});Emit(expected,30,{41,40});Emit(expected,32,{42,12,41});Emit(expected,32,{43,12,4});}
        if(i==first_var){Emit(expected,59,{42,17,12});++i;continue;}
        if(i==group){Emit(expected,194,{2,44,10,12});Emit(expected,65,{43,45,17,10,44});Emit(expected,61,{4,46,45});Emit(expected,81,{3,23,46,0});Emit(expected,81,{3,26,46,1});Emit(expected,81,{3,29,46,2});i+=8;continue;}
        const auto x=ops[i++];expected.insert(expected.end(),w.begin()+x.offset,w.begin()+x.offset+x.count);
    }
    const Var vars[]={{first_var,0,0}};const Group groups[]={{group,4,0}};
    const Recipe recipe{Hash(w),Hash(expected),unsigned(w.size()),unsigned(expected.size()),40,first_type,first_var,4,2,12,3,vars,groups};
    const auto rewritten=RewriteRecipe(w,recipe);
    assert(rewritten.words==expected && rewritten.groups==1 && rewritten.guards.size()==1);
    auto corrupt=w;corrupt.back()^=1;assert(RewriteRecipe(corrupt,recipe).words.empty());
    if(argc==3){Save(argv[1],w);Save(argv[2],rewritten.words);}
    std::cout<<"Guard address cases and synthetic matrix rewrite passed\n";
}
