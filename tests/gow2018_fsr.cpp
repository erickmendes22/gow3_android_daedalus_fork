// SPDX-License-Identifier: GPL-2.0-or-later
#include "gow2018_fsr.h"
#include "gow2018_decode.h"
#include "gow57_schedule.h"
#include <cassert>
#include <cmath>
#include <fstream>
#include <set>
using namespace Gow2018;
int main(int argc, char** argv) {
    constexpr Profile modes[]={{960,540,1280,720},{854,480,1280,720},{754,424,1280,720},{640,360,1280,720},
                               {1280,720,1920,1080},{960,540,1920,1080}};
    constexpr Profile bad{960,480,1280,720};
    static_assert(!bad.valid());
    for (const auto p:modes) {
        assert(p.valid());
        assert(std::abs(std::exp2(p.materialBias())*p.ow-p.w)<0.001f);
        struct Basic {} basic;
        struct Parallel {
            bool cached=true;
            bool NeedGowCompute(int handle,bool eligible) {
                cached=handle && eligible;
                return !cached;
            }
        } parallel;
        invalidateCompute110(basic);
        invalidateCompute110(parallel);
        assert(!parallel.cached);
        SceneOrder order;
        for (unsigned i=1;i<=4096;i++) {
            // Multiple MRT draws, exactly one composite and display. Presentation
            // may finish anywhere, and is deliberately not an input here.
            for (unsigned j=0;j<(i%23)+1;j++) order.start();
            order.seal();
            assert(order.consume()==i);
        }
        assert(!order.consume());
        order.seal(); assert(!order.consume());
        order.start(); assert(!order.consume());
        order.start(); order.seal(); order.seal(); assert(!order.consume());
        order.start(); order.seal(); order.start(); assert(!order.consume());
        assert(p.phases()==unsigned(std::round(8.0*p.ow*p.ow/(p.w*p.w))));
        const auto x=(p.w+7)/8, y=(p.h+7)/8;
        assert(fuse110(p,2,2,2,1,true,x,y,1));
        assert(!fuse110(p,1,1,1,0,false,x,y,1));
        assert(!fuse110(p,3,3,3,1,true,x,y,1));
        assert(!fuse110(p,2,0,2,1,true,x,y,1));
        assert(!fuse110(p,2,2,0,1,true,x,y,1));
        assert(!fuse110(p,2,2,2,1,true,x-1,y,1));
        assert(!fuse110(p,2,2,2,1,true,x,y+1,1));
        assert(!fuse110(p,2,2,2,1,true,x,y,2));
        const auto shader=Decode(p.w,p.h);
        std::set<unsigned> bounds;
        for(size_t i=5;i<shader.size();) {
            unsigned n=shader[i]>>16;
            assert(n && n<=shader.size()-i);
            if((shader[i]&65535)==43 && n==4 && shader[i+1]==9) bounds.insert(shader[i+3]);
            i+=n;
        }
        assert(bounds.contains(p.w) && bounds.contains(p.h));
        if(argc>1) {
            std::ofstream out(std::string(argv[argc-1])+"/decode"+std::to_string(p.w)+".spv",std::ios::binary);
            out.write(reinterpret_cast<const char*>(shader.data()),shader.size()*4);
            assert(out);
            const auto fused=Decode(p.w,p.h,true);
            std::ofstream other(std::string(argv[argc-1])+"/fused"+std::to_string(p.w)+".spv",std::ios::binary);
            other.write(reinterpret_cast<const char*>(fused.data()),fused.size()*4);
            assert(other);
            const auto native=Decode(p.w,p.h,false,true);
            std::ofstream plain(std::string(argv[argc-1])+"/native"+std::to_string(p.w)+".spv",std::ios::binary);
            plain.write(reinterpret_cast<const char*>(native.data()),native.size()*4);
            assert(plain);
        }
        History hist;
        const auto s=p.scale();
        for(unsigned frame=0;frame<256;frame++) {
            assert(hist.restart(frame,16.667f)==(frame==0));
            assert(hist.phase==frame%p.phases());
            // Rasterize a translating plane in current and prior clip coordinates.
            for(int y=0;y<int(p.h);y+=31) for(int x=0;x<int(p.w);x+=29) {
                const int dx=int(frame%29)-14,dy=int(frame%13)-6;
                float nx=2.f*(x+.5f)/p.w-1, ny=1-2.f*(y+.5f)/p.h;
                float px=2.f*(x+.5f-dx)/p.w-1,py=1-2.f*(y+.5f-dy)/p.h;
                assert(std::abs((-float(dx)/p.w)*p.uvScale()[0]+dx)<0.0002f);
                assert(std::abs((-float(dy)/p.h)*p.uvScale()[1]+dy)<0.0002f);
                assert(std::abs((nx-px)*s[0]+dx)<0.0002f);
                assert(std::abs((ny-py)*s[1]+dy)<0.0002f);
            }
            hist.accept(frame,p);
        }
        assert(hist.restart(258,16) && hist.restart(256,151));
        hist.drop();
        assert(hist.restart(256,16) && !hist.phase);
        for (unsigned mask=0;mask<32;mask++) {
            hist.accept(7,p);
            const bool good=hist.inputs(mask&1,mask&2,mask&4,mask&8,8,mask&16 ? 7 : 8);
            assert(good==(mask==7));
            assert(hist.ready==good);
        }
        for (unsigned mask=0;mask<4;mask++) {
            hist.accept(7,p);
            unsigned records=0;
            bool success=hist.dispatch([&]{return mask&1;},[&]{++records;return mask&2;});
            assert(records==(mask&1));
            assert(success==(mask==3));
            assert(hist.ready==success);
        }
        // Feed private SPIR-V captures only when explicitly provided locally.
        if (argc!=3) continue;
        std::string resolution=std::to_string(p.w)+"x"+std::to_string(p.h);
        setenv("GOW2018_FSR","1",1);
        setenv("GOW3_RENDER_RES",resolution.c_str(),1);
        for(const std::string shader:{"a78f6982","417fd8da","2b5ba6df"}) {
            std::ifstream in(std::string(argv[1])+"/00000000"+shader+"-0.spv",std::ios::binary|std::ios::ate);
            assert(in && in.tellg()>0);
            std::vector<uint32_t> words(size_t(in.tellg())/4);
            in.seekg(0); in.read(reinterpret_cast<char*>(words.data()),words.size()*4);
            assert(in);
            if (shader=="a78f6982") assert(Gow57::sky95(words));
            if (shader=="417fd8da") assert(Gow57::remap58(words));
            if (shader=="2b5ba6df") assert(Gow57::order(words,131106) && Gow57::tile89(words,0x2b5ba6df));
            std::set<uint32_t> constants;
            for(size_t i=5;i<words.size();) {
                auto n=words[i]>>16;
                assert(n>0 && n<=words.size()-i);
                if((words[i]&65535)==43 && n==4) constants.insert(words[i+3]);
                i+=n;
            }
            if(shader=="a78f6982") assert(constants.contains(p.w) && constants.contains(p.h));
            std::ofstream out(std::string(argv[2])+"/"+resolution+"-"+shader+".spv",std::ios::binary);
            out.write(reinterpret_cast<const char*>(words.data()),words.size()*4);
            assert(out);
        }
    }
}
