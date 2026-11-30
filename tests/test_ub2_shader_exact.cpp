// SPDX-License-Identifier: GPL-2.0-or-later
#include "video_core/renderer_vulkan/ub2_shader_exact.h"
#include <cassert>
#include <fstream>
#include <initializer_list>
using namespace Vulkan::Ub2ShaderExact;
static void Add(std::vector<Word>& w,Word opcode,std::initializer_list<Word> args) {
    w.push_back((Word(args.size()+1)<<16)|opcode);
    w.insert(w.end(),args);
}
static void Save(const char* path,const std::vector<Word>& w) {
    std::ofstream f(path,std::ios::binary);
    f.write(reinterpret_cast<const char*>(w.data()),w.size()*sizeof(Word));
    assert(f.good());
}
int main(int argc,char** argv) {
    // Valid synthetic compute SPIR-V; no captured game data.
    std::vector<Word> w{0x07230203,0x00010000,0,64,0};
    Add(w,17,{1}); Add(w,14,{0,1}); Add(w,15,{5,5,0x6e69616d,0});
    Add(w,16,{5,17,1,1,1}); Add(w,19,{1}); Add(w,21,{2,32,0});
    Add(w,33,{3,1}); Add(w,43,{2,7,1}); Add(w,43,{2,8,2});
    Add(w,54,{1,5,0,3}); Add(w,248,{6});
    Add(w,128,{2,9,7,8}); Add(w,128,{2,10,7,8});
    Add(w,132,{2,11,10,8}); Add(w,253,{}); Add(w,56,{});
    unsigned n=0;
    auto out=Eliminate(w,n);
    assert(n==1 && out.size()+5==w.size());
    std::vector<Instruction> ops; assert(Parse(out,ops));
    bool rewritten=false;
    for(const auto& op:ops) if(op.op==132) rewritten=out[op.at+3]==9;
    assert(rewritten);
    assert(Optimize(w).words.empty());
    auto structural = OptimizeStructural(w);
    assert(structural.removed == 1 && structural.words == out);
    auto bad=w; bad.push_back(0); n=0; assert(Eliminate(bad,n).empty() && n==0);
    auto unknown=w; Add(unknown,255,{10}); n=0;
    assert(Eliminate(unknown,n).empty() && n==0);
    if(argc==3) { Save(argv[1],w); Save(argv[2],out); }
}
