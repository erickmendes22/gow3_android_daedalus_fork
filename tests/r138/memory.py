"""Run after layers.py, with the same output directory. Host only."""
from pathlib import Path
import subprocess as sp
import sys
import os

root = Path(__file__).resolve().parents[2]
out = Path(sys.argv[1]).resolve()
vk = out / 'candidate/gpu/shadps4/video_core/renderer_vulkan'
launcher = (root/'tools/android/bionic/run-bionic.sh').read_text()
selection = launcher[launcher.index('ram_profile() {'):launcher.index('# One immutable selection')]
source = (vk/'vk_staging_buffer_pool.cpp').read_text()
tick = source[source.index('void StagingBufferPool::TickFrame()'):source.index('void StagingBufferPool::TrimRing')]
tick = tick.replace('StagingBufferPool::','')
(out/'ram.cpp').write_text(r"""
#include "gow138_ram.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <vector>
using u64 = std::uint64_t;
namespace Gow118 { bool enabled(){return true;} std::atomic<bool> trim{false}; }
constexpr u64 BLOCK_SIZE=16ull<<20;
struct Ring {std::vector<int> blocks; unsigned current;};
struct Entry {Entry* buffer; u64 SizeBytes(){return BLOCK_SIZE;}};
Ring rings[1]{};
std::vector<Entry> large_caches[1];
u64 frame=0,trimmed=0,cold_reuses146=0;
bool reclaim138=false, observed=false;
void TrimRing(Ring&,bool trim){observed=trim;}
void TrimLarge(std::vector<Entry>&,bool){}
void PublishStats(){}
""" + tick + r"""
int main(int argc,char** argv){
    const auto p=Gow138Ram::selected();
    const unsigned high=std::atoi(argv[1]);
    assert(p.high_mib==high && p.keep_mib==unsigned(std::atoi(argv[2])));
    assert(p.cap(6)==unsigned(std::atoi(argv[3])) && !p.cap(0) && p.cap(1)==1);
    auto sample=[](unsigned mib){
        rings[0].blocks.resize(mib/16);
        frame+=15;
        TickFrame();
        return observed;
    };
    if(high){
        assert(!sample(high-16));
        Entry e{&e}; large_caches[0].push_back(e);
        assert(sample(high-16));
        large_caches[0].clear();
        assert(sample(high*3/4));
        assert(!sample(high*3/4-16));
    }else assert(!sample(2048));
    Gow118::trim=true;
    assert(sample(0));
}
""")
sp.run(['g++','-std=c++20','-I',vk,out/'ram.cpp','-o',out/'ram'],check=True)
for total, override, expected in [
    ('7600000','','8'), ('9437184','','8'), ('9437185','','12'),
    ('11600000','','12'), ('13631488','','12'), ('13631489','','16'), ('17825792','','16'), ('17825793','','stock'),
    ('0','','stock'), ('','','stock'), ('bad','','stock'),
    ('7600000','stock','8'), ('16000000','8','16'), ('7600000','12','8'),
    ('11600000','8','12')
]:
    (out/'meminfo').write_text(f'MemTotal: {total} kB\nSwapTotal: 8000000 kB\n')
    code = 'setting(){ echo 12; }\n'+selection.replace('/proc/meminfo','./meminfo')+'echo "$GOW138_RAM_PROFILE"'
    result = sp.check_output(['sh','-eu','-c',code],cwd=out,text=True,
                             env=dict(os.environ,GOW138_RAM_PROFILE=override)).splitlines()[-1]
    assert result==expected,(total,override,result)
    args={'8':'512 128 2','12':'768 256 4','16':'1280 512 6','stock':'0 512 6'}[expected]
    sp.run([out/'ram',*args.split()],env=dict(os.environ,GOW138_RAM_PROFILE=result),check=True)
print('15 automatic selections, staging hysteresis, driver pressure and worker caps passed')
