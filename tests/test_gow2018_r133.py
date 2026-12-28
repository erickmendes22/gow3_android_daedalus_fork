"""Check constant ring reuse against the observed submission timeline."""
from pathlib import Path
import tempfile
import unittest
from test_gow2018_r130 import ROOT, VK, overlay, execute


class R133(unittest.TestCase):
    def test_reuse(self):
        with tempfile.TemporaryDirectory() as tmp:
            overlay(Path(tmp))
            code = (Path(tmp)/VK.relative_to(ROOT)/'vk_constant_ring.h').read_text()
        code = code[code.index('    std::optional<u64> Allocate'):code.index('    Scheduler& scheduler;')]
        code = code[:code.index('    [[nodiscard]] u8* Data')] + code[code.index('    [[nodiscard]] u64 Position'):]
        tail = (VK/'vk_constant_ring.h').read_text()
        execute(r"""
#include <array>
#include <atomic>
#include <cassert>
#include <cstdint>
#include <optional>
using u64=uint64_t;
struct Mock {
    u64 tick=1,known=0,device=0,queries=0;
    Mock* GetWorkSemaphore(){return this;}
    bool IsFree(u64 t)const{return known>=t;}
    void Refresh(){++queries;known=device;}
    u64 CurrentTick()const{return tick;}
};
struct Ring {
    static constexpr u64 Capacity=1024;
    Mock scheduler;
""" + code + tail[tail.index('    u64 position ='):tail.rindex('} // namespace')] + r"""
int main() {
    Ring r;
    auto& s=r.scheduler;
    for(int i=0;i<4;i++){
        assert(r.Allocate(256,64)==i*256);
        r.Stamp(r.Position());++s.tick;
    }
    assert(!r.Allocate(64,64)&&s.queries==1);
    s.device=s.known=1;
    assert(r.Allocate(256,64)==0&&s.queries==1);
    s.device=2;
    assert(!r.Allocate(512,64)&&s.queries==2);
    s.device=3;
    assert(r.Allocate(512,64)==256&&s.queries==3);
    assert(!r.Allocate(256,64)&&s.queries==3);
    r.Stamp(r.Position());
    assert(!r.Allocate(256,64)&&s.queries==4);
    s.device=4;
    assert(r.Allocate(256,64)==768&&s.queries==5);
    assert(!r.Allocate(64,64)&&s.queries==5);
}
""")
