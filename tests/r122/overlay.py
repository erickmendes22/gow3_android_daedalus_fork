"""Host checks of the actual ordered Android overlays. No GPU or APK."""
from pathlib import Path
import tempfile,subprocess,shutil,unittest
ROOT=Path(__file__).resolve().parents[2]
TOOLS=ROOT/'tools/android/bionic'
def exercise(src):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        exe = path / 'test'
        subprocess.run(['g++','-std=c++20','-O2','-x','c++','-','-o',exe],input=src,text=True,check=True)
        subprocess.run([exe],check=True,timeout=30,stderr=subprocess.PIPE)

class Overlay(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp=tempfile.TemporaryDirectory()
        cls.work=Path(cls.tmp.name)
        cls.vk=cls.work/'gpu/shadps4/video_core/renderer_vulkan'
        for name in ['shim','shadps4']:
            shutil.copytree(ROOT/'gpu'/name,cls.work/'gpu'/name)
        for name in ['parallel','r54','r55','r56','r57','r59','r60','r61','r68','r82','r83','r84','r86','r92','r93','r122']:
            args=['git','apply']+(['--recount'] if name=='parallel' else [])
            patch=TOOLS/f'gow2018-{name}.patch'
            if name=='r122':
                cls.original=(cls.vk/'vk_rasterizer.cpp').read_text()
            subprocess.run([*args,patch],cwd=cls.work,check=True)
        subprocess.run(['git','apply','--check','-R',patch],cwd=cls.work,check=True)
    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()
    def test_compute(self):
        h=(self.vk/'vk_scheduler.h').read_text()
        r=(self.vk/'vk_rasterizer.cpp').read_text()
        for key in ['dispatchIndirect(','.dispatch(','CheckInputRead(', 'pipeline->BindResources(', 'CapturePredicate(', 'runtime.FlushBarriers(']:
            self.assertEqual(self.original.count(key),r.count(key))
        self.assertIn('if (bind122) cmdbuf.bindPipeline',r)
        for p in ['vk_predication.cpp','../texture_cache/tile_manager.cpp']:
            self.assertIn('scheduler.NeedGowCompute({}, false);',(self.vk/p).read_text())
        methods=h[h.index('    void PrepareIndirect122'):h.index('    Desc61& Descriptor61')]
        exercise(r"""
#include <bits/stdc++.h>
namespace vk {using Pipeline=void*;}
struct Model {
    bool is_rendering{};
    std::vector<int> push59,desc59;
    void *gow_index{}, *gow_compute{};
    unsigned gow_cs_seen{},gow_cs_reused{};
    void EndRendering(){is_rendering=false;push59.clear();desc59.clear();gow_index=gow_compute=nullptr;}
""" + methods + r"""
};
int main(){
    Model m{};
    int handles[4]{};
    std::mt19937 g(122);
    void *bound=nullptr;
    unsigned skips=0;
    for(unsigned i=0;i<200000;++i){
        auto event=g()%8;
        if(event==0){m.EndRendering();bound=nullptr;}
        if(event==1){m.NeedGowCompute({},false);bound=&handles[3];}
        if(event==2){m.is_rendering=true;bound=nullptr;}
        m.push59.push_back(1);m.desc59.push_back(1);m.gow_index=handles;
        m.PrepareIndirect122();
        assert(!m.is_rendering && m.push59.empty() && m.desc59.empty() && !m.gow_index);
        bool eligible=g()%4!=0;
        void* next=&handles[g()%3];
        if(m.NeedGowCompute(next,eligible))bound=next;
        else {assert(eligible);++skips;}
        assert(next==bound);
    }
    assert(skips>0);
    std::cout<<skips<<" redundant binds avoided on synthetic sequence\n";
}
""")
    def test_fsr(self):
        s=(self.vk/'gow2018_fsr.inc').read_text()
        old=(ROOT/'gpu/shadps4/video_core/renderer_vulkan/gow2018_fsr.inc').read_text()
        for key in ['cmd.blitImage(', 'Capture106::Save(', 'cmd.dispatch(', 'ffxVkPortableUpscaleContextRecordDispatch(']:
            self.assertEqual(s.count(key),old.count(key))
        self.assertEqual(s.split('if (packed112) {')[-1].split('} else {')[0],
                         old.split('if (packed112) {')[-1].split('} else {')[0])
        block=s.split('never scale twice.')[1].split('vk::ImageBlit region')[0]
        self.assertEqual(block.count('if (capture112)'),2)
        self.assertIn('imageMemoryBarrierCount=2,.pImageMemoryBarriers=blit122.data()',block)
        for line in block.splitlines():
            if line.strip().startswith('barrier('):
                self.assertIn(line.strip().replace('barrier(','transition109(').rstrip(';'),block)

    def mrt_source(self):
        src=(self.vk/'vk_scheduler.cpp').read_text()
        patch = (ROOT / 'tools/android/bionic/gow2018-parallel.patch').read_text()
        method = patch.split('+    bool CanContinue', 1)[1].split('\n+    }', 1)[0]
        method = 'bool CanContinue' + method.replace('\n+', '\n') + '\n}'
        mask = src[src.index('static unsigned ReloadMask101'):src.index('void Scheduler::BeginRendering')]
        body = src.split('void Scheduler::BeginRendering(const RenderState& new_state) {')[1]
        body = body.split('    const bool adjacent56')[0]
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

if __name__=="__main__":
    unittest.main()
