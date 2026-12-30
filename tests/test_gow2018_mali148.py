"""Exercise the actual applied queue, affinity fallback and launch policy on a host."""
import subprocess
import unittest
import tempfile
from pathlib import Path

ROOT=Path(__file__).resolve().parents[1]
VK=ROOT/'gpu/shadps4/video_core/renderer_vulkan'
TOOLS=ROOT/'tools/android/bionic'

def run_cpp(code):
    with tempfile.TemporaryDirectory() as d:
        subprocess.run(['g++','-std=c++20','-pthread','-x','c++','-','-o',d+'/test'],input=code,text=True,check=True)
        subprocess.run([d+'/test'],check=True,timeout=20)

class Mali148(unittest.TestCase):
    def test_profile(self):
        script=(TOOLS/'run-bionic.sh').read_text().split('# Scope the CSF profile')[1]
        script=script[script.index('case '):script.index('esac')+4]
        for action in ('game','precompile','probe'):
            for key in ('68d4eccc1442cb0bef08228c90127388e68bf6087898abc492c717b9a06ca61f','other',''):
                env={'GOW3_VULKAN_DRIVER':'/drivers/'+key+'/libvulkan_panfrost.so','action':action}
                output=subprocess.check_output(['/bin/sh','-eu','-c',script+'\n/usr/bin/env'],env=env,text=True)
                for pair in ('GOW_MALI148=1','PANVK_KBASE_GPU_SEMAPHORE_WAITS=0','PANVK_KBASE_THREADED_SUBMIT=0','GOW3_FRAMES_AHEAD=1','GOW3_MALI_CPU_PRESENT=1','GOW3_VK_MAX_IN_FLIGHT=2'):
                    self.assertEqual(pair in output.splitlines(),len(key)==64)

    def test_worker(self):
        diff=(TOOLS/'gow2018-r148.patch').read_text()
        code='\n'.join(l[1:] for l in diff.splitlines() if l.startswith('+'))
        methods=code[code.index('void Swapchain::StartWorker'):code.index('void Swapchain::Deliver')]
        run_cpp(r"""
#include <thread>
#include <mutex>
#include <condition_variable>
#include <deque>
#include <cassert>
struct Swapchain {
    struct Job { unsigned frame; };
    std::mutex queue_mutex;
    std::condition_variable cv;
    std::deque<Job> jobs;
    std::thread worker;
    bool stopping{};
    unsigned sent{};
    void StartWorker();
    void StopWorker();
    void Deliver(Job job) { assert(job.frame==sent++); }
};
"""+methods+r"""
int main(){
    Swapchain s;
    for(unsigned round=0;round<128;round++){
        s.StartWorker();
        for(unsigned i=0;i<128;i++){
            { std::lock_guard lock{s.queue_mutex};s.jobs.push_back({128*round+i}); }
            s.cv.notify_one();
        }
        s.StopWorker();
        assert(s.sent==128*(round+1)&&s.jobs.empty());
    }
}
""")

    def test_restricted_affinity(self):
        src=(VK/'gow3_affinity.h').read_text()
        pin=src[src.index("inline int Pin("):src.index("inline void Audit(")]
        run_cpp(r"""
#include <sched.h>
#include <cstdlib>
#include <cerrno>
#include <cassert>
enum class Worker {GpuComm,DrawRec,VkRecorder};
cpu_set_t allowed{},last{};
int simulate(int,size_t,const cpu_set_t* set){
    CPU_AND(&last,set,&allowed);
    if(CPU_COUNT(&last))return 0;
    errno=EINVAL;return -1;
}
#define sched_setaffinity simulate
"""+pin+r"""
int main(){
    setenv("GOW_MALI148","1",1);
    for(int mask=1;mask<256;mask++){
        CPU_ZERO(&allowed);
        for(int i=0;i<8;i++)if(mask&(1<<i))CPU_SET(i,&allowed);
        for(int i=6;i<=7;i++){
            cpu_set_t target{}; CPU_SET(i,&target);
            assert(Pin(0,target,allowed,i==6?Worker::GpuComm:Worker::DrawRec)==0);
            assert(CPU_COUNT(&last)==1);
            if(mask&(1<<i))assert(CPU_ISSET(i,&last));
        }
    }
}
""")
