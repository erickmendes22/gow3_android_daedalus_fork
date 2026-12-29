"""Run the production backing and DMA paths with byte-addressed host buffers."""
from pathlib import Path
import tempfile
import subprocess
import unittest

CACHE = Path(__file__).resolve().parents[1] / "gpu/shadps4/video_core/buffer_cache"

class MaliArenaTest(unittest.TestCase):
    def test_backing(self):
        source = (CACHE / "buffer_cache.cpp").read_text()
        methods = source[source.index("void BufferCache::SynchronizeDmaBuffers()"):
                         source.index("const Buffer* BufferCache::GetArena(")]
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / "arena"
            subprocess.run(["c++", "-std=c++20", "-I", str(CACHE), "-x", "c++", "-",
                            "-o", str(exe)], input=STUB + methods + MAIN, text=True, check=True)
            subprocess.run([exe], check=True)

STUB = r"""
#include "gow_mali.h"
#include <array>
#include <cassert>
#include <cstring>
#include <deque>
#include <memory>
#include <vector>
using namespace VideoCore;
using u64 = uint64_t;
using VAddr = u64;
constexpr u64 operator""_MB(unsigned long long n) {return n << 20;}
#define ASSERT(x) assert(x)
#define ASSERT_MSG(x,...) assert(x)
namespace vk { using DeviceAddress=u64; struct BufferCopy {u64 srcOffset,dstOffset,size;}; }
enum class MemoryType {DeviceLocal,HostUncached};
struct Instance {u64 GetMaxBufferSize() {return 256_MB;}};
struct Buffer {
    u64 cpu_addr;
    bool backed_arena{};
    mutable std::vector<unsigned char> bytes;
    Buffer(Instance&,u64 addr,u64 size,MemoryType):cpu_addr(addr),bytes(size,0xcc){}
    u64 SizeBytes() const {return bytes.size();}
    u64 BufferDeviceAddress() const {return reinterpret_cast<u64>(bytes.data());}
};
struct Runtime {
    void FillBuffer(Buffer* b,u64 off,u64 n,int x) {memset(b->bytes.data()+off,x,n);}
    void CopyBuffer(const Buffer* a,const Buffer* b,const std::array<vk::BufferCopy,1>& regions){
        for (auto [src,dst,n]:regions) {
            assert(src+n<=a->SizeBytes() && dst+n<=b->SizeBytes());
            memcpy(b->bytes.data()+dst,a->bytes.data()+src,n);
        }
    }
};
struct Pool {
    Instance i;
    Buffer data{i,0,4096,MemoryType::HostUncached};
    struct Slot {Buffer* buffer; unsigned char* mapped; u64 offset; void Flush()const{}};
    Slot Request(u64 n,MemoryType) {assert(n+8<=4096);return {&data,data.bytes.data()+8,8};}
};
struct Backing {u64 start,end; u64 lower()const{return start;} u64 upper()const{return end;}};
struct Ranges:std::vector<Backing>{
    void ForEachInRange(u64 lo,u64 hi,auto f) {
        for(auto r:*this) if(r.start<hi && lo<r.end) f(r);
    }
};
struct Raster {void ForEachMappedRangeInRange(u64 lo,u64 n,auto f){f(Backing{lo,lo+n});}};
struct BufferCache {
    Instance instance;
    Runtime runtime;
    Pool staging_pool;
    Raster rasterizer;
    Ranges resident_ranges;
    bool backed_arenas=true;
    u64 arena_page_bits=8,block_shift=4,num_arena_pages=32,backed_bytes=0;
    std::array<const Buffer*,32> address_space{};
    std::deque<Buffer> arenas;
    std::unique_ptr<Buffer> bda_pagetable_buffer =
        std::make_unique<Buffer>(instance,0,4096,MemoryType::DeviceLocal);
    const Buffer* GetBackedArena(u64,u64);
    void SynchronizeDmaBuffers();
    bool IsRegionCpuModified(u64,u64) {return true;}
    u64 synced=0;
    void SynchronizeMemory(const Buffer* b,u64 addr,u64 n,bool,bool) {
        assert(addr>=b->cpu_addr && addr+n<=b->cpu_addr+b->SizeBytes());
        synced+=n;
    }
};
"""
MAIN = r"""
int main(){
    for(int mask=0;mask<32;mask++){
        bool arm=mask&16,b2=mask&8,i2=mask&4,b=mask&2,i=mask&1;
        assert(GowMali::Robust(arm,b2,i2,b,i)==(arm?((b2||b)&&(i2||i)):(b2&&i2)));
        assert(GowMali::NeedsBacking(arm?0x13b5:0x5143,b,i)==(arm&&(!b||!i)));
    }
    BufferCache cache;
    auto a=cache.GetBackedArena(1,2);
    auto b=cache.GetBackedArena(3,3);
    auto c=cache.GetBackedArena(5,6);
    cache.resident_ranges.push_back({44,50});
    cache.resident_ranges.push_back({81,90});
    for(auto r:cache.resident_ranges) for(u64 j=r.start*16;j<r.end*16;j++){
        auto old=cache.address_space[j>>8];
        old->bytes[j-old->cpu_addr]=j%251+1;
    }
    cache.SynchronizeDmaBuffers();
    assert(cache.synced==15*16);
    auto merged=cache.GetBackedArena(2,5);
    assert(merged->cpu_addr==256 && merged->SizeBytes()==6*256);
    assert(cache.GetBackedArena(1,6)==merged && cache.arenas.size()==4);
    for(u64 j=256;j<7*256;j++){
        bool live=(j>=44*16&&j<50*16)||(j>=81*16&&j<90*16);
        assert(merged->bytes[j-256]==(live?j%251+1:0));
        if(live){
            u64 addr;
            memcpy(&addr,cache.bda_pagetable_buffer->bytes.data()+8*(j/16),8);
            assert(addr+j%16==merged->BufferDeviceAddress()+j-256);
        }
    }
    cache.SynchronizeDmaBuffers();
    assert(cache.synced==30*16);
}
"""
