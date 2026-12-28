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


class Regression124(unittest.TestCase):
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

    def test_compaction_and_layout(self):
        vk = CORE / 'renderer_vulkan'
        gfx = (vk/'vk_graphics_pipeline.cpp').read_text()
        for text in ['.stageFlags = AllGraphicsStageBits,','.offset = 0,',
                     '.size = sizeof(Shader::PushData),','.pushConstantRangeCount = 1,']:
            self.assertIn(text,gfx)
        patch=(ROOT/'tools/android/bionic/gow2018-r61.patch').read_text()
        block=patch[patch.index('+    std::span<const vk::WriteDescriptorSet> active_writes'):
                    patch.index('+    if (!IsCompute()) {',patch.index('+    unsigned omitted61=0;'))]
        body='\n'.join(l[1:] for l in block.splitlines() if l.startswith('+'))
        exercise(r"""
#include <bits/stdc++.h>
namespace vk { using WriteDescriptorSet=std::array<unsigned long,8>; }
int main(){
    std::mt19937_64 rng(124);
    for(unsigned i=0;i<100000;++i){
        const unsigned n=i%65;
        std::vector<vk::WriteDescriptorSet> set_writes(n),ref;
        auto mask=rng();
        bool apply61=i%7!=0;
        struct Delta{bool comparable;uint64_t mask;unsigned omitted;} delta61{i%13!=0,mask,0};
        for(unsigned j=0;j<n;++j){
            for(auto& w:set_writes[j])w=rng();
            if(!(mask&(1ULL<<j))) ++delta61.omitted;
            if(!apply61||!delta61.comparable||(mask&(1ULL<<j)))ref.push_back(set_writes[j]);
        }
""" + body + r"""
        assert(std::ranges::equal(active_writes,ref));
    }
}
""")
