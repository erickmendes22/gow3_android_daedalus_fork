import pathlib
import subprocess
import tempfile
import unittest


class Renderer102(unittest.TestCase):
    def test_arithmetic_and_vertex_state(self):
        folder = pathlib.Path(__file__).resolve().parents[1] / "gpu/shadps4/video_core/renderer_vulkan"
        source = (folder / "vk_rasterizer.cpp").read_text()
        state = source.split("void Rasterizer::EmitVertexBuffers() {", 1)[1]
        state = state[state.index("    Gow109::Range changed"):state.index("    scheduler.ReserveRecordData(")]
        program = r"""
#include "gow57_schedule.h"
#include "gow109_draw.h"
#include <cassert>
#include <random>
using namespace Gow57;
struct State {
    std::vector<W> bindings, attributes, host_buffers, host_offsets, host_sizes;
    W num_buffers{};
    bool operator==(const State&) const = default;
};
struct Recorder {
    struct Epoch { W id{}; W VertexEpoch102() { return id; } } scheduler;
    State last_vertex102, actual;
    W vertex_epoch102=~0u, skipped_layout102{}, skipped_streams102{}, vertex_calls102{};
    void draw(State& v) {
        const W num_buffers=v.num_buffers;
        const bool dynamic_input=true;
        STATE_CODE
        if (sendLayout) { actual.bindings=v.bindings; actual.attributes=v.attributes; }
        if (sendStreams) {
            actual.host_buffers=v.host_buffers; actual.host_sizes=v.host_sizes;
            actual.host_offsets=v.host_offsets; actual.num_buffers=num_buffers;
        }
    }
};
int main(){
    std::vector<W> w{0x07230203,0x10300,0,64,0,
        4u<<16|15,0,1,0,4u<<16|71,10,30,0,3u<<16|71,20,42,3u<<16|71,21,42,
        4u<<16|59,2,10,3,5u<<16|54,2,1,0,3,
        5u<<16|133,2,20,4,5,5u<<16|129,2,21,20,6,3u<<16|62,10,21};
    auto shared=w;
    shared.insert(shared.end(),{3u<<16|62,11,21});
    assert(!varyings102(shared));
    auto motion=w;
    motion[6]=4;
    assert(!varyings102(motion,true));
    assert(varyings102(w)==1);
    assert(!varyings102(w));
    Recorder r;
    std::mt19937 rng(102);
    State v{{1},{2},{3},{4},{5},1};
    for(int i=0;i<100000;i++){
        switch(rng()%10) {
        case 0: ++r.scheduler.id; r.actual={}; break;
        case 1: v.attributes[0]=rng();break;
        case 2: v.host_sizes[0]=rng();break;
        case 3: v.host_offsets[0]=rng();break;
        case 4: v.host_buffers[0]=rng();break;
        case 5: v.bindings[0]=rng();break;
        }
        r.draw(v);
        assert(r.actual==v);
    }
}
""".replace("STATE_CODE", state)
        with tempfile.TemporaryDirectory() as tmp:
            exe = pathlib.Path(tmp) / "check"
            subprocess.run(["g++", "-I", str(folder), "-std=c++20", "-O2", "-x", "c++",
                            "-", "-o", str(exe)], input=program, text=True, check=True)
            subprocess.run([str(exe)], check=True)
