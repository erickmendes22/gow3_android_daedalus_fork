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

    def test_sparse_compute_state(self):
        # R149 removed temporary checkpoints. Exercise live sparse queue
        # indexing through the same accessor that the renderer calls.
        core = Path(__file__).resolve().parents[1] / 'gpu/shadps4/video_core'
        header = (core/'amdgpu/liverpool.h').read_text()
        constants = header[header.index('static constexpr u32 GfxQueueId'):header.index('enum ContextRegs')]
        accessor = header[header.index('inline ComputeProgram& GetCsRegs()'):header.index('struct AscQueueInfo')]
        queues = next(line for line in header.splitlines() if 'mapped_queues{}' in line)
        execute("""
#include <array>
#include <cassert>
using u32 = unsigned;
struct GPU {
""" + constants + """
    using ComputeProgram = u32;
    struct GpuQueue { ComputeProgram cs_state{}; };
    u32 curr_qid{};
""" + queues + accessor + """
};
int main() {
    GPU gpu;
    static_assert(GPU::NumTotalQueues == 57);
    for (auto i : {0u, 5u, 56u}) {
        gpu.curr_qid = i;
        gpu.GetCsRegs() = i + 42;
    }
    for (u32 i = 0; i < GPU::NumTotalQueues; ++i) {
        gpu.curr_qid = i;
        assert(&gpu.GetCsRegs() == &gpu.mapped_queues[i].cs_state);
        assert(gpu.GetCsRegs() == ((i == 0 || i == 5 || i == 56) ? i + 42 : 0));
    }
}
""")

    def test_no_temporary_checkpoint_hooks(self):
        root = Path(__file__).resolve().parents[1]
        vk = root/'gpu/shadps4/video_core/renderer_vulkan'
        self.assertNotIn('session_graphics.inc', (vk/'vk_rasterizer.cpp').read_text())
        self.assertNotIn('session_runtime.inc', (root/'src/probe.c').read_text())
        self.assertIn('runtime_savedata_resolve', (root/'src/runtime_savedata.c').read_text())

    def test_upscaler_scratch_image_allocation(self):
        # Both required images and optional upscaler targets share Create.
        cache = Path(__file__).resolve().parents[1]/'gpu/shadps4/video_core/texture_cache'
        header = (cache/'image.h').read_text()
        source = (cache/'image.cpp').read_text()
        declaration = next(line for line in header.splitlines() if 'void Create(const vk::ImageCreateInfo&' in line)
        definition = next(line for line in source.splitlines() if 'void UniqueImage::Create(' in line)
        guard = source.split('void UniqueImage::Create(',1)[1].split('ASSERT_MSG(result == VK_SUCCESS',1)[0]
        guard = guard[guard.rindex('if (optional'):]
        execute("""
#include <cassert>
namespace vk { struct ImageCreateInfo {}; }
struct UniqueImage {
    int result = 0;
    bool reached_required_check = false;
""" + declaration + """
};
constexpr int VK_SUCCESS = 0;
""" + definition + guard + """
    reached_required_check = true;
}
int main() {
    UniqueImage img;
    img.result = -2;
    img.Create({}, true);
    assert(!img.reached_required_check);
    img.Create({});
    assert(img.reached_required_check);
    img.reached_required_check = false;
    img.result = VK_SUCCESS;
    img.Create({}, true);
    assert(img.reached_required_check);
}
""")

    def test_parallel_image_patch(self):
        # Fail before compiling the serial renderer if the R54 context drifts.
        import subprocess
        root = Path(__file__).resolve().parents[1]
        subprocess.run(['git', 'apply', '--check',
                        '--include=gpu/shadps4/video_core/texture_cache/image.cpp',
                        'tools/android/bionic/gow2018-r54.patch'], cwd=root, check=True)
