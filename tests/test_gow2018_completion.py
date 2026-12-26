"""Compile the production completion paths with a simulated Vulkan timeline."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"


@unittest.skipUnless(shutil.which("g++"), "requires a C++20 compiler")
class Completion(unittest.TestCase):
    def test_timeline_wait(self):
        code = (VK / "vk_semaphore.cpp").read_text()
        impl = code[code.index("void Semaphore::Wait("):code.index("} // namespace Vulkan")]
        source = r"""
#include <cassert>
#include <cstdint>
using u64 = uint64_t;
constexpr u64 WAIT_TIMEOUT = ~u64{0};
namespace vk {
enum class Result { eSuccess, eTimeout };
struct SemaphoreWaitInfo {
    unsigned semaphoreCount;
    const unsigned* pSemaphores;
    const u64* pValues;
};
}
struct Device {
    u64 signal = 0, waits = 0;
    Device& GetDevice() { return *this; }
    vk::Result waitSemaphores(const vk::SemaphoreWaitInfo* info, u64 timeout) {
        assert(timeout == WAIT_TIMEOUT && info->semaphoreCount == 1);
        assert(*info->pSemaphores == 17 && *info->pValues == 9);
        if (++waits == 1) return vk::Result::eTimeout;
        signal = *info->pValues;
        return vk::Result::eSuccess;
    }
};
struct Semaphore {
    Device instance;
    struct Handle { unsigned number=17; unsigned& get(){return number;} } semaphore;
    u64 cached=0, polls=0;
    bool IsFree(u64 tick) { return cached >= tick; }
    void Refresh(){ ++polls; cached=instance.signal; }
    void Wait(u64);
    void WaitAfterPoll(u64);
};
""" + impl + r"""
int main(){
    Semaphore s;
    s.Refresh();
    assert(!s.IsFree(9));
    s.WaitAfterPoll(9);
    assert(s.polls==2 && s.instance.waits==2 && s.IsFree(9));
    s.WaitAfterPoll(9);
    assert(s.polls==2 && s.instance.waits==2);
    Semaphore normal;
    normal.instance.signal=10;
    normal.Wait(9);
    assert(normal.polls==1 && normal.instance.waits==0);
    Semaphore blocked;
    blocked.Wait(9);
    assert(blocked.polls==2 && blocked.instance.waits==2 && blocked.IsFree(9));
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "timeline"
            subprocess.run(["g++", "-std=c++20", "-x", "c++", "-", "-o", exe],
                           input=source, text=True, check=True)
            subprocess.run([exe], check=True, timeout=10)

    def test_copy_epochs(self):
        source = r"""
#include "gpu/shim/gow3_copy.h"
#include <atomic>
#include <array>
#include <cstdint>
#include <cassert>
#include <thread>
extern "C" {std::uint64_t runtime_disabled_optimizations=0;}
int main(){
    for (int round=1;round<=5000;round++) {
        std::array<int,8> data{};
        std::atomic<int> callbacks{};
        for (int i=0;i<8;i++) {
            Gow3Copy::Async([&,i]{data[i]=round;});
            if (i==3) Gow3Copy::AfterCopies([&]{
                for (int j=0;j<4;j++) assert(data[j]==round);
                assert(callbacks.fetch_add(1)==0);
            });
        }
        Gow3Copy::AfterCopies([&]{
            for(int value:data) assert(value==round);
            assert(callbacks.fetch_add(1)==1);
        });
        Gow3Copy::WaitAsync();
        assert(callbacks.load()==2);
        Gow3Copy::WaitAsync();
    }
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            (path / "common").mkdir()
            (path / "common/thread.h").write_text(
                "namespace Common {inline void SetCurrentThreadName(const char*){}}")
            exe = path / "epochs"
            subprocess.run(["g++", "-std=c++20", "-O2", "-pthread", "-I", tmp, "-I", ROOT,
                            ROOT / "gpu/shim/gow3_copy.cpp", "-x", "c++", "-", "-o", exe],
                           input=source, text=True, check=True)
            for workers in ("0", "1", "2", "4"):
                subprocess.run([exe], env=dict(os.environ, GOW3_COPY_THREADS=workers),
                               check=True, timeout=20)
