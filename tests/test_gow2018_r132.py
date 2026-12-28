"""R132 host regression tests for the Android overlay and producer-side caches."""
from pathlib import Path
import subprocess
import tempfile
import unittest
from test_gow2018_r131 import ROOT, execute, fixture, overlay


class R132(unittest.TestCase):
    def test_regions(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / 'regions'
            subprocess.run(['cc', '-O3', '-ffunction-sections', '-fdata-sections',
                            '-I', ROOT/'src', '-I', ROOT/'tests/r122', '-pthread',
                            '-Wl,--gc-sections', '-o', exe, '-x', 'c', '-'],
                           text=True, check=True, input=r"""
#define main clamp_main
#include "clamp.c"
#undef main
int main(void) {
    check();
    test_initialize();
    for(unsigned i=0;i<4095;i++){
        uintptr_t lo,hi;
        int mapped;
        assert(runtime_memory_clamp(where(i),65536)==65536);
        assert(runtime_memory_region(where(i)+32,&lo,&hi,&mapped));
        assert(lo==where(i)&&hi==where(i+1)&&mapped);
    }
    write_lock();
    test_maps[1].kind=KIND_RESERVED;
    write_unlock();
    assert(!runtime_memory_is_mapped(where(1),128));
    assert(runtime_memory_clamp(where(0),65536)==32768);
    assert(runtime_memory_clamp(where(1),8)==0);
}
""")
            subprocess.run([exe], check=True, timeout=15)

    def test_a840(self):
        with tempfile.TemporaryDirectory() as tmp:
            overlay(Path(tmp))
            cpp = fixture(Path(tmp))
        execute(cpp[:cpp.rindex('}')] + r"""
    for(bool fs:{false,true}) {
        Info i;
        i.sw_stage=fs?SwStage::Fragment:SwStage::Vertex;
        i.pgm_hash=fs?0xd2a7adbc:0xd81b9b00;
        i.buffers.resize(6);
        for(auto& b:i.buffers){b.s.x=1;b.s.num_records=fs?65536:4096;}
        unsigned slot=fs?0:4;
        auto& d=i.buffers[slot];
        Profile p{2};p.uniform_adreno840=true;
        for(unsigned mask:{512,4096,4608,128}){
            d.used_types=mask;
            d.s.num_records=fs?65536:4096;
            Spec old(i,rt,p,3);
            for(unsigned n=0;n<6;n++)
                assert(old.buffers[n].uniform_buffer_size_log2==
                    (slot==n&&mask!=128?(fs?16:12):0));
            for(unsigned size:{0,4096,4097,65536,65537}){
                d.s.num_records=size;
                for(unsigned addr:{0,256,260}){
                    d.s.base_address=addr;
                    assert(old.MatchesBound120(i,rt,3,p)==(old==Spec(i,rt,p,3)));
                }
                d.s.base_address=256;
            }
        }
    }
}
""")

    def test_precommit(self):
        with tempfile.TemporaryDirectory() as tmp:
            overlay(Path(tmp))
            src = (Path(tmp)/'gpu/shadps4/video_core/renderer_vulkan/vk_rasterizer.cpp').read_text()
        body = src[src.index('void Rasterizer::RetireWrites132'):src.index('bool Rasterizer::PendingWriteOverlaps')]
        execute(r"""
#include <vector>
#include <cassert>
using VAddr=unsigned long long;
using u64=VAddr;
struct PendingWrite {VAddr begin,end; u64 position;};
struct Rasterizer {
    std::vector<PendingWrite> pending_writes;
    VAddr pending_min=0,pending_max=0;
    unsigned pending_checks=17;
    void RetireWrites132(u64);
};
""" + body + r"""
int main(){
    Rasterizer r;
    r.pending_writes={{1,4,16},{6,8,18},{12,18,17}};
    r.RetireWrites132(17);
    assert(r.pending_writes.size()==1&&r.pending_min==6&&r.pending_max==8);
    r.RetireWrites132(18);
    assert(r.pending_writes.empty()&&r.pending_min==~VAddr{0}&&!r.pending_max);
}
""")
