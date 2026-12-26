"""Exercise the packaged scheduler and HDR consumer with controlled device completions."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VC = Path("gpu/shadps4/video_core")
GPU = ROOT / "tools/android/bionic"


def between(text, start, end):
    a = text.index(start)
    return text[a:text.index(end, a)]


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs C++20 and git")
class R82(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.where = p = Path(tmp.name)
        files = [VC / name for name in ("renderer_vulkan/vk_scheduler.cpp",
                 "renderer_vulkan/vk_scheduler.h", "buffer_cache/buffer_cache.cpp")]
        for f in files:
            (p/f).parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(ROOT/f, p/f)
        for patch in sorted(GPU.glob("gow2018-*.patch")):
            subprocess.run(["git","apply",*(["--recount"] if "parallel" in patch.name else []), *["--include="+str(f) for f in files],
                            patch], cwd=p, check=True)
        cls.cpp, cls.header, cls.buffer = [(p/f).read_text() for f in files]
        (p/"common").mkdir()
        (p/"common/thread.h").write_text("namespace Common {inline void SetCurrentThreadName(const char*){}}")

    def execute(self, src, workers=(2,)):
        p = self.where
        (p/"case.cpp").write_text("""#include <bits/stdc++.h>
#include "gpu/shim/gow3_copy.h"
extern "C" {std::uint64_t runtime_disabled_optimizations=0;}
using namespace std;
using u64=uint64_t;using VAddr=u64;using u8=uint8_t;
""" + src)
        subprocess.run(["g++", "-std=c++20","-pthread","-O2","-I.", "-I",ROOT,
                        "case.cpp", ROOT/"gpu/shim/gow3_copy.cpp","-o","case"],cwd=p,check=True)
        for n in workers:
            subprocess.run(["./case"],cwd=p,env=dict(os.environ,GOW3_COPY_THREADS=str(n)),
                           timeout=25,check=True)

    def test_fence_order_and_reuse(self):
        batch = between(self.header, "    void BatchGuestCopy", "    /// Runs")
        calls = between(self.cpp, "void Scheduler::SignalAfterHostCopies", "void Scheduler::KickRecording")
        self.assertNotIn("Record([",calls)
        self.assertIn("scheduler.BatchGuestCopy(item);", self.buffer)
        self.assertIn("FlushGuestBatch();", self.cpp[self.cpp.index("// Queue pending CPU batches"):])
        self.execute(r"""
namespace Gow3Stats {
int deferred_signal_wait_ns,host_copies_wait_ns,copy_threads_wait_ns;atomic<int> host_copy_waits{};
struct WaitTimer{int n;};
}
namespace Gow3Toggle {int OrderedGuestWrites;bool Disabled(int){return false;}}
struct Scheduler {
    vector<Gow3Copy::Item> guest_batch;
    u64 guest_bytes=0,host_copies_issued=0;
    atomic<u64> host_copies_done{},deferred_signals_issued{};
    shared_ptr<atomic<u64>> deferred_signals_done=make_shared<atomic<u64>>(0);
    bool deferred=true;
    bool IsRecordingDeferred(){return deferred;}
    void KickRecording(bool){host_copies_done.store(host_copies_issued);}
""" + batch + calls.replace("Scheduler::","") + r"""
};
static void copy_item(const Gow3Copy::Item& item) {
    if(item.extra%29==0)this_thread::yield();
    memcpy((void*)item.destination,(void*)item.source,item.size);
}
int main(){
 Scheduler s;
 atomic<unsigned> signals{};
 array<array<unsigned,513>,8> src{},dst{};
 unsigned id=0;
 for(unsigned frame=1;frame<=200;frame++){
    s.deferred=frame%11!=0;
    if(frame%19==0)++s.host_copies_issued;
    for(unsigned g=0;g<8;g++){
        src[g].fill(++id);
        for(unsigned j=0;j<513;j++)
            s.BatchGuestCopy({copy_item,nullptr,(u64)&src[g][j],(u64)&dst[g][j],4,j});
        s.SignalAfterHostCopies([&,g,id]{
            assert(s.host_copies_done==s.host_copies_issued);
            assert(signals.load()+1==id);
            for(auto x:dst[g])assert(x==id);
            src[g].fill(~id);
            signals.fetch_add(1);
        });
    }
    if(frame%2)s.WaitDeferredSignals();
    s.WaitHostCopies();
    s.WaitDeferredSignals();
    assert(signals==id);
    assert(s.guest_batch.empty());
 }
 // Only contiguous runs with identical allocation and callback may merge.
 for(int i=0;i<8;i++)src[0][i]=100+i;
 dst[0].fill(0);
 auto push=[&](unsigned a,unsigned b,unsigned allocation){
   s.BatchGuestCopy({copy_item,nullptr,(u64)&src[0][a],(u64)&dst[0][b],4,allocation});
 };
 push(0,0,10);push(1,1,10);
 assert(s.guest_batch.size()==1&&s.guest_batch.front().size==8);
 push(2,2,11);push(4,3,11);push(5,5,11);
 assert(s.guest_batch.size()==4);
 s.WaitHostCopies();
 assert(dst[0][0]==100&&dst[0][1]==101&&dst[0][2]==102&&dst[0][3]==104);
 assert(dst[0][4]==0&&dst[0][5]==105);
 if (Gow3Copy::Enabled()) {
    assert(Gow3Copy::AllCopiesIdle());
    unsigned result=0;
    Gow3Copy::QueueCopy({copy_item,nullptr,(u64)&id,(u64)&result,4,0});
    assert(Gow3Copy::Idle() && !Gow3Copy::AllCopiesIdle());
    s.WaitHostCopies();
    assert(result==id && Gow3Copy::AllCopiesIdle());
    atomic<bool> release{}, started{};
    Gow3Copy::Async([&]{started=true;while(!release)this_thread::yield();result=42;});
    while(!started)this_thread::yield();
    assert(!Gow3Copy::AllCopiesIdle());
    release=true;
    s.WaitHostCopies();
    assert(result==42);
 }
 // Publish a partial batch on B and retire on A after the stage handoff.
 jthread b([&]{s.BatchGuestCopy({copy_item,nullptr,(u64)&id,(u64)&dst[0][0],4,0});});
 b.join();
 s.WaitHostCopies();assert(dst[0][0]==id);
}
""", (0,1,2,4))

    def test_hdr_timeline(self):
        body = between(self.buffer, "    if (early && early->hdr_enabled && early->hdr_tagged",
                       "    // Keep the exact demand-time ranges")
        self.assertIn("eHostRead",body)
        body = body.replace(between(body,"        runtime.CopyBuffer","        h.previous_tick ="),
                            "        record(next_offset);\n")
        self.execute(r"""
namespace Gow3Stats {atomic<u64> gpu_frames{};}
namespace GowGraphicsLog {
atomic<u64> hdrSecondReady{},earlyWaits{},hdrWaitUs{},earlyHits{},earlyIssued{},earlyBytes{},
 hdr_reason[7]{},downloads{},downloadBytes{};
struct Times{void Add(long,long,long){}} hdr_timing[2];
void TraceRange(const char*,u64,u64){}
}
struct Buffer{};
struct Early{
 static constexpr u64 Window=64;
 bool hdr_enabled=true,hdr_tagged=true;
 u64 hdr_addr=1024,previous_addr{},previous_tick{},previous_frame{},previous_epoch{},
     older_tick{},older_offset{},hdr_offset{};
 const Buffer* previous_arena{};
 chrono::steady_clock::time_point previous_flush_end{};
 struct {u64 epoch=1;u64 token(u64){return epoch;}} hdr55;
 struct {
   array<u8,192> mapped_data{};
   u64 tick[192]{},ready=0;
   void Invalidate(u64 o,u64 n){assert(n==16&&tick[o]&&tick[o]<=ready);}
 } storage;
};
struct Test {
 Early data,*early=&data;
 Buffer source;
 struct S {
   Early& e;u64 next=1;
   u64 CurrentTick(){return next;}
   void Flush(){next++;}
   bool IsFree(u64 t){return t<=e.storage.ready;}
   bool coalesce=false;
   void Wait(u64 t){
     assert(t<next);
     e.storage.ready=max(t,e.storage.ready);
     if(coalesce && t+2<next)e.storage.ready=t+1;
   }
 }scheduler{data};
 struct Mem{
   int out=-1;bool fail=false;
   bool TryWriteBacking(u8*,u8* p,u64 n){if(fail)return false;assert(n==16);
     for(int j=1;j<16;++j)assert(p[j]==p[0]);out=p[0];return true;}
   void UnmarkRegionAsGpuModified(u64,u64){}
 } mem,*memory=&mem,*memory_tracker=&mem;
 bool OwnsReadbackQueue(){return true;}
 void record(u64 o){
   assert(o<192&&o%64==0);
   data.storage.tick[o]=scheduler.next;
   memset(data.storage.mapped_data.data()+o,scheduler.next%251,16);
 }
 void demand(){
   Buffer* arena=&source;u64 arena_base=0,device_addr=1024,size=16;
   struct C{u64 size=16,srcOffset=1024,dstOffset=0;};array<C,1> copies{};
""" + body + r"""
   assert(false);
 }
};
int main(){
 Test t;
 u64 valid=0;
 for(u64 i=1;i<=10000;i++){
    auto& h=t.data;h.hdr_tagged=true;
    if(i%17==0){++h.hdr55.epoch;valid=0;}
    if(i%23==0){++Gow3Stats::gpu_frames;valid=0;}
    ++Gow3Stats::gpu_frames;
    t.mem.out=-1;t.mem.fail=i%41==0;
    if(i>3)h.storage.ready=max(h.storage.ready,i-1-i%3);
    u64 want=!valid?i:valid>=2&&h.storage.ready<=i-2?i-2:i-1;
    t.scheduler.coalesce=(i%5==0);
    if(valid>=2 && h.storage.ready<i-2 && t.scheduler.coalesce)want=i-1;
    t.demand();
    assert(t.mem.out==(t.mem.fail?-1:int(want%251)));
    valid=t.mem.fail?0:valid+1;
 }
 assert(GowGraphicsLog::hdrSecondReady>1000);
 assert(GowGraphicsLog::earlyWaits>1000);
}
""")
