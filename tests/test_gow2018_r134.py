"""Check the actual GpuComm submission predicates and completion wakeups."""
from pathlib import Path
import unittest
from test_gow2018_r130 import execute

class Queue134(unittest.TestCase):
    def test_submission_transitions(self):
        base = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/amdgpu'
        h = (base/'liverpool.h').read_text()
        c = (base/'liverpool.cpp').read_text()
        def body(name):
            return h.split('    void '+name,1)[1].split('\n    }',1)[0].split('{',1)[1]
        self.assertEqual(c.count('if (wake) submit_cv.notify_one();'), 2)
        self.assertEqual(c.count('num_submits.fetch_add(1) == 0'), 2)
        self.assertIn('CompleteSubmit134();',c)
        execute(r"""
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cassert>
struct Queue {
    struct CV : std::condition_variable {
        int calls=0;
        void notify_all(){++calls; std::condition_variable::notify_all();}
    } idle_cv;
    std::atomic<unsigned> num_submits{};
    std::mutex submit_mutex;
    void Wait(){""" + body('WaitGpuIdle') + """
    }
    void Finish(){""" + body('CompleteSubmit134') + """
    }
};
int main(){
    Queue q;
    for(int round=0;round<128;round++){
        q.num_submits=64;
        std::thread a([&]{q.Wait();}), b([&]{q.Wait();});
        for(int i=1;i<64;i++)q.Finish();
        assert(q.idle_cv.calls==round);
        q.Finish();a.join();b.join();
        assert(q.idle_cv.calls==round+1 && q.num_submits==0);
    }
}
""")

    def test_session_sparse_compute_state(self):
        path = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/renderer_vulkan/session_graphics.inc'
        source = path.read_text()
        self.assertNotIn('num_mapped_queues', source)
        save, restore = [s for s in source.splitlines() if 'f.programs[i]' in s]
        check = next(s for s in source.splitlines() if 'static_assert(GPU::NumTotalQueues' in s)
        execute("""
#include <array>
#include <cassert>
using u32 = unsigned;
struct GPU {
    static constexpr u32 NumTotalQueues = 1 + 7*8;
    struct Queue { u32 cs_state; };
    std::array<Queue,NumTotalQueues> mapped_queues{};
};
int main() {
    GPU gpu;
    struct { std::array<u32,GPU::NumTotalQueues> programs{}; } f;
    for (auto i : {0, 5, 56}) gpu.mapped_queues[i].cs_state = i+42;
""" + check + save + """
    for (auto& q : gpu.mapped_queues) q.cs_state = 100;
""" + restore + """
    for(u32 i=0;i<GPU::NumTotalQueues;i++)
        assert(gpu.mapped_queues[i].cs_state == ((i==0 || i==5 || i==56) ? i+42 : 0));
}
""")
