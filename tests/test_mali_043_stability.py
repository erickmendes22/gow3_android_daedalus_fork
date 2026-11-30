"""Regression for the actual VMA splitter and Mali presentation contracts."""
from pathlib import Path
import subprocess
import tempfile
import unittest

R=Path(__file__).resolve().parents[1]
VK=R/"gpu/shadps4/video_core/renderer_vulkan"

class Stability(unittest.TestCase):
    def test_actual_vma_split(self):
        source=(R/"src/runtime_memory.c").read_text()
        functions=source[source.index("static size_t vma_index("):source.index("/* Range [start,end) split")]
        prefix="""
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
enum {KIND_RESERVED=1,KIND_DIRECT,KIND_FLEXIBLE};
typedef struct {uintptr_t start,end;int kind,prot,type;uint64_t phys;} Vma;
static Vma *vmas; static size_t vma_count,vma_capacity;
static int fail_alloc;
static void *checked_realloc(void *p,size_t n) {return fail_alloc?NULL:realloc(p,n);}
#define realloc checked_realloc
"""
        main="""
#undef realloc
int main(void) {
    for(int kind=KIND_RESERVED;kind<=KIND_FLEXIBLE;++kind) {
        vma_count=0;vma_capacity=0;vmas=NULL;
        assert(vma_insert(0,(Vma){0x10000,0x18000,kind,2,0,0x80000})==0);
        assert(split_at(0x12000)==0 && split_at(0x16000)==0);
        assert(vma_count==3 && vmas[0].end==0x12000 && vmas[1].end==0x16000);
        assert(vmas[1].phys==0x80000+(kind==KIND_RESERVED?0:0x2000));
        assert(vmas[2].phys==0x80000+(kind==KIND_RESERVED?0:0x6000));
        vma_erase(1,1);
        assert(vma_count==2 && vmas[1].start==0x16000);
        vma_capacity=vma_count; fail_alloc=1;
        assert(split_at(0x17000)==-1 && vmas[1].end==0x18000 && vma_count==2);
        fail_alloc=0;free(vmas);
    }
    return 0;
}
"""
        with tempfile.TemporaryDirectory() as d:
            p=Path(d)/"split.c"; p.write_text(prefix+functions+main)
            subprocess.run(["cc","-std=c11","-O2","-Wall","-Wextra","-Werror",str(p),"-o",str(Path(d)/"test")],check=True)
            subprocess.run([str(Path(d)/"test")],check=True)

    def test_present_ownership(self):
        p=(VK/"vk_presenter.cpp").read_text()
        worker=p.split("void Presenter::MaliCpuPresentWorker",1)[1].split("void Presenter::CompleteMaliCpuPresentation",1)[0]
        self.assertLess(worker.index("--mali_cpu_inflight"),worker.index("ReturnMaliCpuFrame"))
        complete=p.split("void Presenter::CompleteMaliCpuPresentation",1)[1].split("void Presenter::ReturnMaliCpuFrame",1)[0]
        self.assertNotIn("free_queue.push",complete)
        self.assertIn("waitSemaphores(",p.split("const auto free_frame",1)[1].split("if (window.GetWidth()",1)[0])
        self.assertIn("DumpSubmissionHistory",p.split("Frame* Presenter::GetRenderFrame",1)[1])

    def test_external_inputs_and_transport(self):
        p=(VK/"gow3_lsfg.cpp").read_text()
        self.assertIn("GOW3_MALI_BLOODFRAME_INPUTS_SEEDED",p)
        self.assertLess(p.index("other.used = true"),p.index("api->present(ctx.id"))
        self.assertIn("api->wait(context->id, WaitNs) != 0",p)
        transport=(R/"tools/android/bionic/patch_bloodframe_panvk_transport.py").read_text()
        self.assertIn("transferInput && transferOutput ? LSFG::AhbTransportMode::TransportOnly",transport)
        self.assertIn("VK_DRIVER_ID_MESA_PANVK",transport)
        self.assertIn("patch_bloodframe_panvk_transport.py",(R/"tools/android/build_framegen.sh").read_text())

if __name__=="__main__": unittest.main()
