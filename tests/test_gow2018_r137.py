"""Apply the Android layer sequence, then exercise first use and queue pressure."""
from pathlib import Path
import re, shutil, subprocess, tempfile, unittest
from test_gow2018_r130 import ROOT, BIONIC, VK, execute

class Ordered137(unittest.TestCase):
    def test_layer_and_queue(self):
        with tempfile.TemporaryDirectory() as folder:
            tmp=Path(folder)
            patch=BIONIC/'gow2018-r137.patch'
            paths=re.findall(r'^\+\+\+ b/(gpu/.*)$',patch.read_text(),re.M)
            for rel in paths:
                if rel.endswith('/gow137_queue.h'):
                    continue
                (tmp/rel).parent.mkdir(exist_ok=True,parents=True)
                shutil.copyfile(ROOT/rel,tmp/rel)
            for rev in "parallel r54 r55 r56 r57 r59 r60 r61 r68 r82 r83 r84 r86 r92 r93 r122 r130".split():
                old=BIONIC/f'gow2018-{rev}.patch'
                flags=['--recount'] if rev=='parallel' else []
                src=old.read_text()
                files=['--include='+p for p in paths if '+++ b/'+p+'\n' in src]
                if files:
                    subprocess.run(['git','apply',*flags,*files,old],cwd=tmp,check=True)
            subprocess.run(['git','apply',patch],cwd=tmp,check=True)
            vk=tmp/VK.relative_to(ROOT)
            queue=(vk/'gow137_queue.h').read_text()
            gfx=(vk/'vk_graphics_pipeline.cpp').read_text()
            self.assertIn('AwaitDriver137();', (vk/'vk_pipeline_common.h').read_text())
            self.assertIn('data=sdata, stages137=std::move(shader_stages)',gfx)
            self.assertNotIn('runtime_infos[',gfx.split('auto create137 =')[1].split('if (!queue137)')[0])
            self.assertIn('host_only', (vk/'vk_presenter.cpp').read_text())
            subprocess.run(['git','apply','-R','--check',patch],cwd=tmp,check=True)
            execute(queue.replace('#pragma once','')+r"""
#include <array>
#include <cassert>
int main(){
 for (int workers : {0,2}) {
    std::array<std::atomic<int>,1024> slots{};
    std::vector<std::shared_future<void>> waits;
    {
        Gow137::Queue queue(workers);
        for(int i=0;i<1024;++i) {
            waits.emplace_back(queue.Submit([&,i]{
                if ((i&7)==0) std::this_thread::sleep_for(std::chrono::microseconds(100));
                ++slots[i];
            }));
            if (i==511) queue.Drain();
        }
        for (int i=0;i<512;++i) {waits[i].get();assert(slots[i]==1);}
    }
    for(int i=0;i<1024;++i){waits[i].get();assert(slots[i]==1);}
 }
}
""")
