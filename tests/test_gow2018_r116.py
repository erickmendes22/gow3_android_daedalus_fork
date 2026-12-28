import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT/'gpu/shadps4/video_core/renderer_vulkan'


class Cache116(unittest.TestCase):
    def test_pair_and_retention(self):
        source=r"""
#include "gow116_pair.h"
#include "gow116_memory.h"
#include <cassert>
#include <atomic>
#include <barrier>
#include <memory>
#include <thread>
int main() {
    Gow116::Recent r;
    for(unsigned second=100;second<114;second++) {
        unsigned tick=(second-100)*900;
        auto limit=tick>240 ? tick-240 : 0;
        assert(r.cutoff(second,tick,limit,700,850) == (second>108 ? tick-7200 : 0));
        assert(r.cutoff(second,tick,limit,820,850)==limit);
        assert(r.cutoff(second,tick,limit,960,850)==limit);
    }
    assert(r.cutoff(200,11900,11660,710,850)==11660);
    Gow116::PairLane slot;
    int calls=0;
    auto work=[&]{++calls;};
    assert(slot.submit(work));
    assert(!slot.submit(work));
    assert(slot.join() && calls==1);
    for(int i=0;i<1000;i++){assert(slot.submit(work));assert(slot.join());}
    assert(calls==1001);
    std::barrier both(2);
    bool complete=false;
    auto result=Gow116::paired(true,[&]{
        both.arrive_and_wait();
        return std::make_unique<int>(42);
    },[&]{both.arrive_and_wait();complete=true;});
    assert(complete && *result==42);
    assert(Gow116::paired(false,[]{return 23;},[]{assert(false);})==23);
    std::atomic<unsigned> count{};
    auto run=[&]{
        for(int i=0;i<2500;i++){
            bool done=false;
            auto a=Gow116::paired(true,[&]{return i;},[&]{done=true;++count;});
            if(!done){done=true;++count;}
            assert(a==i && done);
        }
    };
    std::thread b(run),c(run);
    b.join();c.join();assert(count==5000);
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/'pair'
            subprocess.run(['c++','-std=c++20','-pthread','-O2','-Wall','-Wextra',
                            '-I',VK,'-x','c++','-','-o',exe],input=source,text=True,check=True)
            subprocess.run([exe],timeout=15,check=True)

    def test_stage_binding_and_guard(self):
        source = (VK/'vk_pipeline_serialization.cpp').read_text()
        self.assertIn('if (perm_hash_ar != expected) return false;', source)
        self.assertIn('spec.info = &info;', (VK/'vk_pipeline_cache.h').read_text())
        self.assertNotIn('Matches111', (VK/'vk_pipeline_cache.cpp').read_text())
        self.assertIn('if (synchronous && requested == saved) continue;',
                      (VK/'vk_pipeline_cache.cpp').read_text())
