from pathlib import Path
import subprocess
import tempfile
import unittest


class Presentation114(unittest.TestCase):
    def test_skipped_fence(self):
        root = Path(__file__).resolve().parents[1]
        src = (root/'gpu/shadps4/video_core/renderer_vulkan/vk_presenter.cpp').read_text()
        block = src[src.index('    const auto skip_frame ='):src.index('    // Only reset with')]
        shim = r"""
#include <cassert>
#include <cstdio>
#define ASSERT_MSG(x,...) assert(x)
#define LOG_WARNING(...)
namespace vk {enum class Result{eSuccess};}
int state;
struct Frame {int ready_semaphore=41, ready_tick=17, present_done=77;};
struct Device {
    Device& GetDevice(){return *this;}
    vk::Result resetFences(int f) {
        assert(!state && f==77); state=1; return vk::Result::eSuccess;
    }
} instance;
struct SubmitInfo {
    void AddWait(int s,int v){assert(state==1 && s==41 && v==17); state=2;}
    void AddSignal(int f){assert(state==2 && f==77); state=3;}
};
struct Queue {
    void Flush(SubmitInfo&){assert(state==3); state=4;}
} present_scheduler;
struct Surface {
    int w=1, failures=0;
    int GetWidth(){return w;}
    int GetHeight(){return 1;}
    void UpdateVsync(){}
    void Recreate(int,int){}
    bool AcquireNextImage(){return failures--<=0;}
} window,swapchain;
void present(Frame* frame) {
    auto free_frame=[](){assert(state==4); state=5;};
""" + block + r"""
    assert(state==0);
}
int main(){
    Frame f;
    for(int i=0;i<4;++i){
        state=0;
        window.w=i==3?0:1;
        swapchain.failures=i;
        present(&f);
        assert(state==(i>=2?5:0));
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/'skip'
            subprocess.run(['c++','-std=c++20','-x','c++','-','-o',exe],input=shim,text=True,check=True)
            subprocess.run([exe],check=True)
