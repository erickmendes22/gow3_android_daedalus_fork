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
    std::vector<W> code={0x07230203,0x10000,0,15,0,
        (5u<<16)|128,1,5,3,4,(5u<<16)|128,1,6,4,3,
        (5u<<16)|128,1,7,5,6,(3u<<16)|62,2,7};
    auto original=code;
    auto expected=code;
    std::swap_ranges(expected.begin()+5,expected.begin()+10,expected.begin()+10);
    Profile87 test{12,W(code.size()),1,fingerprint87(code),fingerprint87(expected)};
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
