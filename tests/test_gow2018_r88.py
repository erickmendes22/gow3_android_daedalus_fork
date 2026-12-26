from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VC = ROOT/'gpu/shadps4/video_core'


class Output88(unittest.TestCase):
    def test_ahb_crop_and_coverage(self):
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp)/'check'
            subprocess.run(['g++','-O2','-std=c++20','-I',str(VC),'-x','c++','-','-o',str(exe)],
                input=r"""
#include "renderer_vulkan/gow88_output.h"
#include <cassert>
#include <cmath>
#include <vector>
#include <random>
struct Offset {int x,y,z;};
struct Area {Offset dstOffsets[2];};
struct Rect {Offset offset; struct {unsigned width,height;} extent;};
struct State {
    uint16_t width=16384,height=16384,num_color_attachments=0,num_layers=1;
    struct {bool image_view=false;} depth_stencil_attachment;
};
int main(){
    Area a{{{0,0,0},{1280,720,1}}};
    assert(Gow88::covers(a,1280,720));
    assert(!Gow88::covers(a,1920,1080));
    assert(!Gow88::covers(a,1280,721));
    a.dstOffsets[0].x=1;
    assert(!Gow88::covers(a,1280,720));
    a.dstOffsets[0].x=0;
    a.dstOffsets[1].z=0;
    assert(!Gow88::covers(a,1280,720));
    std::mt19937 rng(88);
    for(int n=0;n<100000;n++){
        State st;
        std::vector<Rect> rects;
        unsigned w=1,h=1;
        for(int j=n%17;j>0;j--){
            int x=rng()%1024,y=rng()%1024;
            unsigned dx=rng()%17000,dy=rng()%17000;
            rects.push_back({{x,y,0},{dx,dy}});
            w=std::max(w,x+dx); h=std::max(h,y+dy);
        }
        switch(n%6){
        case 0:st.num_color_attachments=5;break;
        case 1:st.depth_stencil_attachment.image_view=true;break;
        case 2:st.num_layers=2;break;
        case 3:rects.push_back({{-1,0,0},{1,1}});break;
        }
        Gow88::boundEmpty(st,rects);
        if(n%6<4 || rects.empty())assert(st.width==16384 && st.height==16384);
        else assert(st.width==std::min(w,16384u) && st.height==std::min(h,16384u));
    }
    for(int k=0;k<1024;k++){
        float x=k/1023.f;
        float linear=x<12.92f*.0031308f?x/12.92f:std::pow((x+.055f)/1.055f,2.4f);
        float out=linear<.0031308f?12.92f*linear:1.055f*std::pow(linear,1.f/2.4f)-.055f;
        assert(std::lround(x*255)==std::lround(out*255));
    }
}
""", check=True, text=True)
            subprocess.run([str(exe)], check=True)

    def test_output_dependencies(self):
        source=(VC/'renderer_vulkan/vk_presenter.cpp').read_text()
        section=source[source.index('void Presenter::Present(Frame*'):]
        for key in ['frame->width == extent.width','frame->height == extent.height',
                    'frame->source_format == swapchain.GetSurfaceFormat().format',
                    'frame->source_format == vk::Format::eR8G8B8A8Unorm','!frame->is_hdr']:
            self.assertIn(key,section)
        ordered=['pre_barriers','if (!full)', 'cmdbuf.clearColorImage','clear_done',
                 'if (direct)', 'cmdbuf.copyImage(', 'cmdbuf.blitImage(', 'post_barriers',
                 'info.AddSignal','swapchain.Present()']
        indices=[section.index(t) for t in ordered]
        self.assertEqual(indices,sorted(indices))
        shader=(VC/'host_shaders/post_process.frag').read_text()
        self.assertIn('pp.hdr || (pp.srgb_input && pp.gamma == 1.0)',shader)
        self.assertIn('degamma(color_linear.rgb)',shader)
        self.assertNotIn('discard',shader)

    def test_minimum_transition_native(self):
        import platform
        import shutil
        from test_gow2018_surfaces import load
        if (platform.machine() != 'x86_64' or not shutil.which('g++') or
                not Path('/proc/cpuinfo').exists() or ' avx ' not in Path('/proc/cpuinfo').read_text()):
            self.skipTest('requires x86_64 AVX')
        game=load()
        for level in ('0','1','2','3'):
            edits={a:new for a,old,new in game.plan('60','720p','0',model=level)}
            self.assertEqual(0x2fc9bc in edits, level=='3')
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp)
            (path/'blend').write_bytes(edits[0x2fc9bc])
            (path/'blend.S').write_text(r"""
.intel_syntax noprefix
.text
.global apply
apply:
 push rbp
 push rbx
 push r13
 push r15
 mov rbp,rsp
 sub rsp,0x160
 mov [rbp-0x150],rdi
 mov [rbp-0x140],rdx
 mov [rbp-0x148],rcx
 mov edx,r8d
 mov r13d,[rbp+40]
 lea r15,[rdx+rdx*2]
 vmovaps xmm3,xmm0
 vxorps xmm2,xmm2,xmm2
 jmp start
done:
 xor eax,eax
finish:
 mov rsp,rbp
 pop r15
 pop r13
 pop rbx
 pop rbp
 ret
.org done+0xe8
start:
.incbin "blend"
 mov eax,1
 jmp finish
.org done+0xcedc20-0x2fc8d4
.float 1
.section .note.GNU-stack,"",@progbits
""")
            (path/'test.cpp').write_text(r"""
#include <algorithm>
#include <cassert>
#include <cstdint>
struct Row {float lo,hi;uint16_t first,end;};
extern "C" int apply(float*,Row*,uint16_t*,char*,int,int,int,float);
int main(){
 Row rows[9]={}; uint16_t index[10]={}; alignas(16) char data[2048]={};
 for(int i=0;i<8;i++){
   rows[i+1].first=i+1;
   index[i+1]=i;
   *reinterpret_cast<int*>(data+4*i)=128*(i+1)-4*i;
   for(int f=0;f<256;f++)for(int stream=0;stream<=1;stream++)
    for(int last=i;last<=i+1;last++)for(int j=0;j<=128;j++){
     data[128*(i+1)+0x66]=stream?8:0;
     float input=float(j)/128,output=-1;
     int request=apply(&output,rows,index,data,i,f,last,input);
     bool inner=(f&128)&&i<last&&j;
     assert(request==int(inner&&stream));
     assert(output==(inner&&!stream?std::max(0.f,2*input-1):input));
    }
 }
}
""")
            subprocess.run(['g++','-O2','-mavx','-fno-strict-aliasing','test.cpp','blend.S','-o','run'],
                           check=True,cwd=tmp)
            subprocess.run(['./run'],check=True,cwd=tmp,timeout=15)
