"""Check the applied DrawPipe with a real consumer, both wake paths and ring wrap."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile

root = Path(__file__).resolve().parent.parent
v = Path(sys.argv[1]).resolve() / 'candidate/gpu/shadps4/video_core'
pipe = (v / 'renderer_vulkan/vk_draw_pipe.h').read_text()
host = (root / 'r138/pipe.cpp').read_text().split('#include "baseline.inc"')[0]
host = host.replace('#include "scheduler.h"', '').replace('pin(7);', '')
test = r'''
struct Sink {
    u64 count{};
    static void recv(void* p, const u8* data, u32 n) {
        auto& s = *static_cast<Sink*>(p);
        u64 serial;
        memcpy(&serial, data, sizeof serial);
        assert(serial == s.count + 1);
        if (n == 8) this_thread::sleep_for(chrono::milliseconds(3));
        ++s.count;
    }
};
int main() {
    unsetenv("GOW144_NO_TAIL");
    Sink s;
    Vulkan::DrawPipe pipe(Sink::recv, &s);
    auto send = [&](u64 i, u32 n) {
        memcpy(pipe.Begin(n), &i, sizeof i);
        pipe.Commit(n);
    };
    // Long packets must still complete before the producer returns.
    for (u64 i = 1; i <= 5; ++i) {
        send(i, 8);
        pipe.Drain(0, false, 6);
        assert(pipe.Idle() && s.count == i);
    }
    assert(pipe.backoffs144 && pipe.parked >= 3);
    const auto before = pipe.extended144;
    send(6, 8);
    send(7, 8);
    pipe.Drain(0, false, 18);
    assert(s.count == 7 && pipe.extended144 == before);
    for (u64 i = 8; i <= 5000; ++i) {
        send(i, 4096);
        if (i % 127 == 0) {
            pipe.Drain(0, false, 6);
            assert(s.count == i);
        }
    }
    pipe.Drain();
    assert(pipe.Idle() && s.count == 5000);
    this_thread::sleep_for(chrono::milliseconds(2));
    // Destructor requests stop and wakes a parked consumer.
}
'''
with tempfile.TemporaryDirectory() as scratch:
    src = Path(scratch) / 'pipe.cpp'
    src.write_text(host + pipe[pipe.index('namespace Vulkan {'):] + '\n' + test)
    exe = src.with_suffix('')
    sp.run(['g++', '-std=c++20', '-pthread', '-O2', '-I', v/'amdgpu',
            '-I', v, src, '-o', exe], check=True)
    sp.run([exe], check=True, timeout=15)
print("DrawPipe FIFO, long wait, cooldown, ring wrap and stop passed")
