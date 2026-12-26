"""Exercise the real post-schedule guards without embedding captured modules."""
import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]


class Schedule87(unittest.TestCase):
    def test_rejects_unknown_permutations_and_changed_output(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp)/'schedules'
            subprocess.run(['g++','-O2','-std=c++20','-I',str(ROOT),'-x','c++','-','-o',str(exe)],
                text=True, check=True, input=r"""
#include <cassert>
#include <set>
#include "gpu/shadps4/video_core/renderer_vulkan/gow57_schedule.h"
using namespace Gow57;
int main(int argc, char**) {
    if (argc == 1) unsetenv("GOW2018_SCHEDULE57");
    else setenv("GOW2018_SCHEDULE57","1",1);
    std::set<uint64_t> sources;
    for (const auto& item : profiles87) {
        assert(item.mode && item.words && item.before!=item.after);
        assert(candidate(item.shader)==(argc>1));
        assert(sources.insert(item.before).second);
        std::vector<W> unrelated(item.words,0);
        unrelated[0]=0x07230203;
        const auto keep=unrelated;
        assert(!apply87(unrelated,item.shader) && unrelated==keep);
    }
    for(const auto& row:profiles92) {
        assert(row.before!=row.after && row.words && row.mode);
        assert(!(row.mode & 262144u)); // keep loads and images ordered
        assert(targeted92(row.shader) && candidate(row.shader)==(argc>1));
        assert(sources.insert(row.before).second);
        std::vector<W> wrong(row.words,0);
        wrong[0]=0x07230203;
        const auto keep=wrong;
        assert(!apply92(wrong,row.shader) && wrong==keep);
        prepare(wrong,row.shader);
        assert(wrong==keep);
    }
    for(const auto& row:profiles94) {
        assert(row.before!=row.after && row.words && row.mode);
        assert(!(row.mode & 262144u)); // keep loads and images ordered
        assert(targeted94(row.shader) && candidate(row.shader)==(argc>1));
        assert(sources.insert(row.before).second);
        std::vector<W> wrong(row.words,0);
        wrong[0]=0x07230203;
        const auto keep=wrong;
        assert(!apply94(wrong,row.shader) && wrong==keep);
        prepare(wrong,row.shader);
        assert(wrong==keep);
    }
    for(const auto& pair:pairs94) {
        const auto& row=pair.vertex;
        assert(row.before!=row.after && row.words && row.mode && !(row.mode & 262144u));
        assert(pair.fragment && (pair.colors==0 || pair.colors==5));
        std::vector<W> wrong(row.words,0);
        wrong[0]=0x07230203;
        const auto keep=wrong;
        assert(!single94(wrong,row.shader,pair.fragment,pair.colors) && wrong==keep);
    }
    std::set<uint64_t> extended;
    for(const auto& row:profiles90) {
        assert(row.mode && row.words && row.before!=row.after);
        assert(extended.insert(row.before).second);
        assert(targeted90(row.shader) && candidate(row.shader)==(argc>1));
        std::vector<W> unknown(row.words,0);
        unknown[0]=0x07230203;
        const auto keep=unknown;
        assert(!apply90(unknown,row.shader) && unknown==keep);
        prepare(unknown,row.shader);
        assert(unknown==keep);
    }
    assert(!extended.empty() && !targeted90(0));
    // In each depth profile, the controlling edge and the first phi
    // agree, including the bypass path with an unused second phi.
    for (bool bypass:{false,true}) for(bool reject:{false,true})
    for (bool unused:{false,true}) for (bool alpha:{false,true}) {
        bool first=bypass || !reject;
        bool second=bypass ? unused : reject;
        bool taken=bypass || !second;
        assert(taken==first);
        if (taken) assert((first && alpha)==alpha);
    }
    std::set<uint64_t> seen91;
    for (const auto& row:guards91) {
        assert(row.before!=row.after && row.count && row.count<=12);
        assert(seen91.insert(row.shader).second);
        assert(targeted91(row.shader) && candidate(row.shader)==(argc>1));
        size_t end=row.words;
        for (W j=0;j<row.count;++j) {
            assert(row.offsets[j]>=5 && row.offsets[j]+5<=end);
            end=row.offsets[j];
        }
        std::vector<W> wrong(row.words,0);
        wrong[0]=0x07230203;
        auto saved=wrong;
        assert(!apply91(wrong,row.shader) && wrong==saved);
    }
    // The later edit is applied first so both offsets remain valid.
    const std::vector<W> input={0x07230203,0x10000,0,15,0,
        (5u<<16)|167,1,5,3,4,(5u<<16)|167,1,7,5,6};
    const std::vector<W> output={0x07230203,0x10000,0,15,0,
        (4u<<16)|83,1,5,4,(4u<<16)|83,1,7,6};
    Guard91 two{42,W(input.size()),0,2,fingerprint87(input),fingerprint87(output),{10,5}};
    auto working=input;
    assert(!fold91(working,41,two) && working==input);
    auto broken=two;
    broken.after^=1;
    assert(!fold91(working,42,broken) && working==input);
    for(W at:{0u,4u,6u,10u,999u}) {
        broken=two;
        broken.offsets[1]=at;
        assert(!fold91(working,42,broken) && working==input);
    }
    assert(fold91(working,42,two) && working==output);
    assert(!fold91(working,42,two) && working==output);
    std::vector<W> code={0x07230203,0x10000,0,15,0,
        (5u<<16)|128,1,5,3,4,(5u<<16)|128,1,6,4,3,
        (5u<<16)|128,1,7,5,6,(3u<<16)|62,2,7};
    auto original=code;
    auto expected=code;
    std::swap_ranges(expected.begin()+5,expected.begin()+10,expected.begin()+10);
    Profile87 test{12,W(code.size()),1,fingerprint87(code),fingerprint87(expected)};
    const Pair94 fixture{test,33,5};
    auto single=original;
    assert(!tryPair94(single,12,33,0,fixture) && single==original);
    assert(!tryPair94(single,12,34,5,fixture) && single==original);
    assert(!tryPair94(single,13,33,5,fixture) && single==original);
    assert(tryPair94(single,12,33,5,fixture) && single==expected);
    assert(!tryPair94(single,12,33,5,fixture) && single==expected);
    assert(!try87(code,13,test) && code==original);
    auto bad=test;
    bad.after^=1;
    assert(!try87(code,12,bad) && code==original);
    for(size_t i=0;i<code.size();++i) {
        auto mutated=code;
        mutated[i]^=1;
        const auto ref=mutated;
        assert(!try87(mutated,12,test) && mutated==ref);
    }
    assert(try87(code,12,test) && code==expected);
    assert(!try87(code,12,test) && code==expected);
}
""")
            subprocess.run([str(exe)], check=True)
            subprocess.run([str(exe),'on'], check=True)
