"""Linux host checks. No Android toolchain or GPU required."""
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
CORE = ROOT / 'gpu/shadps4/video_core'
SHIM = ROOT / 'gpu/shim'


def exercise(src, pool=False):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        exe = path / 'test'
        sources = []
        if pool:
            (path / 'common').mkdir()
            (path / 'common/thread.h').write_text(
                'namespace Common { inline void SetCurrentThreadName(const char*){} }')
            sources.append(SHIM / 'gow3_copy.cpp')
        subprocess.run(['g++', '-std=c++20', '-O2', '-pthread', '-I', path, '-I', CORE,
                        '-I', SHIM, '-x', 'c++', '-', *sources, '-o', exe],
                       input=src, text=True, check=True)
        for workers in ([0, 1, 2] if pool else [0]):
            env = dict(os.environ, GOW109_SURFACES='1', GOW3_COPY_THREADS=str(workers))
            env.pop('GOW121_LEGACY_UPLOAD', None)
            subprocess.run([exe], check=True, timeout=30, env=env)


class Regression121(unittest.TestCase):
    def test_upload(self):
        buf = (CORE / 'buffer_cache/buffer_cache.cpp').read_text()
        start = buf.index('        // Large streaming requests')
        end = buf.index('        return staging.buffer;', buf.index('struct HostCopy', start))
        run = buf[buf.index('void BufferCache::RunGuestCopy'):].split('\n}', 1)[0] + '\n}'
        exercise(r"""
#include <bits/stdc++.h>
#include "gow3_copy.h"
using namespace std;
using VAddr=uint64_t;
using u64=uint64_t;
using u8=uint8_t;
uint64_t runtime_disabled_optimizations=0;
constexpr u64 operator""_MB(unsigned long long n){return n<<20;}
namespace boost::container {template<class T,int N> using small_vector=vector<T>;}
struct Memory {
    atomic<unsigned> calls{};
    void CopySparseMemory(u64 src,u8* dst,u64 size){
        ++calls;
        memcpy(dst,(void*)src,size);
    }
};
struct Buffer {
    vector<u8> mapped_data;
    mutex m;
    vector<pair<u64,u64>> flushes;
    void Flush(u64 p,u64 n){
        lock_guard guard(m);
        flushes.emplace_back(p,n);
    }
};
struct Staging {
    u8* mapped;
    u64 offset;
    Buffer* buffer;
    void Flush()const{buffer->Flush(0,buffer->mapped_data.size());}
};
struct Region {u64 srcOffset,dstOffset,size;};
struct Arena {u64 cpu_addr;};
struct BufferCache {
    Memory* memory;
    static void RunGuestCopy(const Gow3Copy::Item&);
    void* upload(span<Region> copies, Staging staging, Arena* arena, u64 total_size_bytes){
""" + buf[start:end] + 'return staging.buffer;\n}};\n' + run + r"""
int main(){
    vector<u8> src(32_MB);
    mt19937 rng(121);
    for(auto& b:src)b=rng();
    Arena ar{(u64)src.data()};
    for(auto lengths: vector<vector<u64>>{{4_MB,4_MB},{4_MB,2_MB,3_MB+4096},
            {4_MB,4_MB,4096},{1_MB,2_MB},{9_MB},{4_MB,4_MB,4_MB,4_MB},{4_MB,4_MB,4_MB,4_MB,1_MB},vector<u64>(10,1_MB)}){
        Memory m;
        BufferCache c{&m};
        Buffer b;
        b.mapped_data.resize(20_MB,35);
        Staging st{b.mapped_data.data()+4096,4096,&b};
        vector<Region> regions;
        auto expected=b.mapped_data;
        u64 n=0, chunks=0;
        for(auto len:lengths){
            u64 start=n+4096*(1+regions.size());
            regions.push_back({n,ar.cpu_addr+start,len});
            memcpy(expected.data()+4096+n,src.data()+start,len);
            n+=len;
            chunks+=(len+1_MB-1)/1_MB;
        }
        auto before=regions;
        assert(c.upload(regions,st,&ar,n)==&b);
        atomic<bool> ready=false;
        Gow3Copy::AfterCopies([&]{assert(expected==b.mapped_data);ready=true;});
        Gow3Copy::WaitAsync();
        assert(ready && expected==b.mapped_data);
        for(int i=0;i<regions.size();++i){
            assert(regions[i].srcOffset==before[i].srcOffset+4096);
            assert(regions[i].dstOffset==before[i].dstOffset-ar.cpu_addr);
            assert(regions[i].size==before[i].size);
        }
        bool active=Gow3Copy::Enabled() && lengths.size()>1 && n>=8_MB && n<=16_MB &&
                    *min_element(lengths.begin(),lengths.end())>=1_MB &&
                    *max_element(lengths.begin(),lengths.end())>1_MB;
        assert(m.calls==(active?chunks:lengths.size()));
        if(active){
            sort(b.flushes.begin(),b.flushes.end());
            u64 at=4096;
            for(auto [p,len]:b.flushes){assert(at==p && len>0 && len<=1_MB);at+=len;}
            assert(at==4096+n);
        }
    }
}
""", pool=True)

    def test_write_fault_registry(self):
        exercise(r"""
#include "texture_cache/gow121_pages.h"
#include <cassert>
#include <random>
#include <thread>
#include <barrier>
int main(){
    Gow121::Pages pages;
    std::mt19937 rng(121);
    unsigned refs[4096]{};
    for(unsigned i=0;i<300000;++i){
        auto p=rng()%4096;
        if(!refs[p] || rng()%2){
            pages.inserting(p);
            ++refs[p];
        } else if(!--refs[p]) pages.emptied(p);
        auto q=rng()%4096;
        assert(pages.possible((q<<20)+0xffff8,8)==bool(refs[q]));
        assert(pages.possible((p<<20)+0xffff9,8));
    }
    assert(pages.possible(1ULL<<40,8) && pages.possible(~0ULL,8));
    assert(pages.possible(0,0) && pages.possible(0,4096));
    constexpr auto last=(1ULL<<20)-1;
    std::barrier step(2);
    std::thread reader([&] {
        for(int i=0;i<10000;i++){
            step.arrive_and_wait();
            assert(pages.possible(last<<20,8));
            step.arrive_and_wait();
        }
    });
    for(int i=0;i<10000;i++){
        pages.inserting(last);
        step.arrive_and_wait();
        pages.inserting(last-1);
        pages.emptied(last-1);
        step.arrive_and_wait();
        pages.emptied(last);
        assert(!pages.possible(last<<20,8));
    }
    reader.join();
}
""")

    def mrt_source(self):
        path = 'gpu/shadps4/video_core/renderer_vulkan/vk_scheduler.cpp'
        with tempfile.TemporaryDirectory() as tmp:
            dest = Path(tmp) / path
            dest.parent.mkdir(parents=True)
            dest.write_bytes((ROOT / path).read_bytes())
            for name in ['parallel', 'r54', 'r55', 'r56']:
                patch = ROOT / f'tools/android/bionic/gow2018-{name}.patch'
                subprocess.run(['git', 'apply', *(['--recount'] if name == 'parallel' else []), '--include='+path, patch],
                               cwd=tmp, check=True)
            src = dest.read_text()
        patch = (ROOT / 'tools/android/bionic/gow2018-parallel.patch').read_text()
        method = patch.split('+    bool CanContinue', 1)[1].split('\n+    }', 1)[0]
        method = 'bool CanContinue' + method.replace('\n+', '\n') + '\n}'
        mask = src[src.index('static unsigned ReloadMask101'):src.index('void Scheduler::BeginRendering')]
        body = src.split('void Scheduler::BeginRendering(const RenderState& new_state) {')[1]
        body = body.split('    // Only keep bindings')[0]
        self.assertNotIn('EndRendering();',body[:1000])
        self.assertLess(body.index('CanContinue'), body.index('ReloadMask101'))
        return (r"""
#include <bits/stdc++.h>
using u32=uint32_t;
struct Attachment {
    u32 image_view{}, image_layout{};
    bool has_depth{},has_stencil{},depth_clear{},stencil_clear{},is_clear{};
    bool operator==(const Attachment&)const=default;
};
struct RenderState {
    u32 width{},height{},num_layers{},num_color_attachments{};
    Attachment depth_stencil_attachment,color_attachments[8];
    bool operator==(const RenderState&)const=default;
""" + method + '};\n' + mask + r"""
unsigned scans=0;
unsigned counted(const RenderState&a,const RenderState&b){++scans;return ReloadMask101(a,b);}
struct Scheduler {
    RenderState render_state;
    bool is_rendering{};
    unsigned gow_mrt{},gow_z{},gow_merged{1},gow_saved_ib{};
    int emitted=-1;
    void begin(const RenderState& new_state){
""" + body.replace('ReloadMask101(', 'counted(') + r"""
        emitted=mask101;
        render_state=new_state;
    }
};
""")

    def test_mrt_reload(self):
        exercise(self.mrt_source()+r"""
int main(){
    std::mt19937 rng(121);
    unsigned expected_scans=0;
    for(int i=0;i<200000;i++){
        Scheduler s{};
        s.is_rendering=i%9!=0;
        auto& a=s.render_state;
        a.num_color_attachments=i%2?5:rng()%9;
        for(auto& c:a.color_attachments){c.image_view=rng()%16;c.image_layout=rng()%4;}
        auto& d=a.depth_stencil_attachment;
        d.has_depth=d.has_stencil=true;
        d.image_view=rng()%16;
        auto b=a;
        switch(i%8){
        case 1: ++b.width;break;
        case 2: b.depth_stencil_attachment.depth_clear=true;break;
        case 3: b.color_attachments[0].is_clear=true;break;
        case 4: b.num_color_attachments=rng()%9;break;
        case 5: ++b.color_attachments[4].image_layout;break;
        case 6: b.depth_stencil_attachment.stencil_clear=true;break;
        case 7: std::swap(b.color_attachments[0],b.color_attachments[3]);break;
        }
        int ref=ReloadMask101(a,b);
        if(s.is_rendering && (a==b || a.CanContinue(b)))ref=-1;
        expected_scans+=ref>=0;
        s.begin(b);
        assert(s.emitted==ref && s.render_state==b && scans==expected_scans);
    }
    assert(scans<200000);
    std::cout<<scans<<" reload scans in 200000 transitions\n";
}
""")
