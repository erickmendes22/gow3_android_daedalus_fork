import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from scripts import gow2018 as g

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT/'gpu/shadps4/video_core/renderer_vulkan'
PROFILES = {'720p':'720p', '540p':'540p', '360p':'360p',
            'fsr720q':'540p','fsr720b':'480p','fsr720e':'424p','fsr720p':'360p',
            'fsr1080q':'720p','fsr1080p':'540p'}


class R109(unittest.TestCase):
    def test_refraction(self):
        for preset, mode in PROFILES.items():
            with patch.dict(os.environ,GOW109_SURFACES='1',GOW2018_FSR=str(int(preset.startswith('fsr')))):
                for choice in ['auto','540p','360p','288p','240p','180p']:
                    by_addr={a:n for a,_,n in g.plan('60',mode,'1',reflections=choice)}
                    limit={'auto':1080,'540p':540,'360p':360,'288p':288,'240p':240,'180p':180}[choice]
                    h=min(limit,g.MODES[mode][1])
                    size={288:(512,288),240:(427,240),180:(320,180)}[h] if h<=288 else g.MODES[str(h)+'p']
                    for i in range(4):
                        self.assertEqual(by_addr[0x10097e0+32*i],struct.pack('<II',*size))
                    self.assertEqual(by_addr[0xcec710],struct.pack('<4I',*(g.MODES[mode]*2)))
                for unsafe in ['241p','179p']:
                    with self.assertRaises(ValueError):
                        list(g.plan('60',mode,'1',reflections=unsafe))

    def test_cache_and_packets(self):
        with tempfile.TemporaryDirectory() as td:
            exe=Path(td)/'host'
            subprocess.run(['g++','-O2','-std=c++20','-I',VK,'-x','c++','-','-o',exe],
                           text=True,check=True,input=r"""
#include "gow109_draw.h"
#include "gow109_recipes.h"
#include <array>
#include <cassert>
#include <random>
namespace fs=std::filesystem;
struct Streams {
    std::array<uint64_t,32> host_buffers{},host_offsets{},host_sizes{};
    unsigned num_buffers{};
};
int main(){
    auto root=fs::path("gpu-r106");
    auto folder=[&](char c){ return root/std::string(64,c)/"runtime"; };
    auto write=[&](char c,unsigned profile,int n){
        auto p=folder(c)/"cache/CUSA07408";
        fs::create_directories(p);
        std::ofstream(p/"profile.bin",std::ios::binary).write((char*)&profile,sizeof(profile));
        for(int i=0;i<n;i++)std::ofstream(p/(std::to_string(i)+".key"))<<"key";
        for(auto name:{"x.spv","x.meta","driver.bin","other.tmp"})std::ofstream(p/name)<<"data";
        return p;
    };
    write('a',2,2000);
    assert(Gow109::Seed(folder('b'),1u)==0);
    fs::create_directories(folder('b')/"cache/CUSA07408");
    write('c',1,1);
    auto donor=write('d',1,1426);
    assert(Gow109::Seed(folder('b'),1u)==1426);
    auto dest=folder('b')/"cache/CUSA07408";
    assert(!fs::exists(dest/"driver.bin")&&!fs::exists(dest/"other.tmp"));
    assert(fs::equivalent(dest/"x.spv",donor/"x.spv"));
    std::ofstream(dest/"x.spv.tmp")<<"new";
    fs::rename(dest/"x.spv.tmp",dest/"x.spv");
    assert(fs::file_size(donor/"x.spv")==4);
    assert(!Gow109::Seed(folder('b'),1u));
    assert(!Gow109::Seed(folder('z'),1u));
    for(char id:{'e','f','0','1'}) {
        const auto dir=folder(id)/"cache/CUSA07408";
        fs::create_directories(dir/"driver-v1");
        std::ofstream(dir/"driver-v1/0.bin")<<"keep";
        unsigned expected=id=='0'?2:1;
        if (id!='e') std::ofstream(dir/"profile.bin",std::ios::binary)
            .write((char*)&expected,sizeof(expected));
        if (id=='1') std::ofstream(dir/"local.meta")<<"local";
        bool allowed=id=='e'||id=='f';
        assert(Gow109::Seed(folder(id),1u)==(allowed?1426:0));
        assert(fs::exists(dir/"0.key")==allowed);
        assert(fs::file_size(dir/"driver-v1/0.bin")==4);
        assert(!fs::exists(dir/"driver.bin"));
        assert(!Gow109::Seed(folder(id),1u));
    }
    std::mt19937 rng(109);
    Streams prev,cur,actual;
    for(int i=0;i<100000;i++) {
        if(i%19==0)cur.num_buffers=rng()%33;
        const unsigned j=rng()%32;
        if(i%2)cur.host_offsets[j]=rng();
        if(i%3)cur.host_sizes[j]=rng();
        if(i%5)cur.host_buffers[j]=rng();
        bool valid=i%41!=0;
        if(!valid)actual={};
        auto r=Gow109::UpdateStreams(prev,cur,valid);
        assert(r.first+r.count<=cur.num_buffers);
        for(unsigned k=r.first;k<r.first+r.count;k++){
            actual.host_offsets[k]=cur.host_offsets[k];
            actual.host_sizes[k]=cur.host_sizes[k];
            actual.host_buffers[k]=cur.host_buffers[k];
        }
        for(unsigned k=0;k<cur.num_buffers;k++){
            assert(actual.host_buffers[k]==cur.host_buffers[k]);
            assert(actual.host_sizes[k]==cur.host_sizes[k]);
            assert(actual.host_offsets[k]==cur.host_offsets[k]);
        }
        uint32_t u[32]{},f[64]{},out[96]{};
        auto n=rng()%33,m=rng()%65;
        for(unsigned k=0;k<n;k++)f[k]=u[k]=rng();
        if(m && i%2)f[rng()%m]^=1;
        auto at=Gow109::FlatOffset(u,n,f,m);
        if(at)std::memcpy(out,u,n*4);
        std::memcpy(out+at,f,m*4);
        assert(!std::memcmp(out,u,n*4)&&!std::memcmp(out+at,f,m*4));
    }
}
""")
            subprocess.run([exe],cwd=td,check=True)


class R110(unittest.TestCase):
    def test_surface_edges(self):
        for name in ('240p','180p'):
            w,h=g.SURFACES[name]
            for tile in (8,16):
                valid=bytearray(w*h)
                for y in range((h+tile-1)//tile*tile):
                    for x in range((w+tile-1)//tile*tile):
                        if x<w and y<h:
                            valid[y*w+x]+=1
                self.assertEqual(valid.count(1),w*h)
            for main_w,main_h in g.MODES.values():
                for src,dst in ((w,main_w),(h,main_h)):
                    indices={((2*i+1)*src)//(2*dst) for i in range(dst)}
                    self.assertEqual(indices,set(range(src)))

    def test_volume_coverage(self):
        lut={((3959050260 >> ((i*2)&31))&3,
              (4198580655 >> ((i*2)&31))&3,i>>4) for i in range(64)}
        self.assertEqual(lut,{(i%4,i//4%4,i//16) for i in range(64)})
