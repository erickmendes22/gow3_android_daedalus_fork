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
