"""Exercise the exact Android patch stack without a Vulkan device."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class Mali149(unittest.TestCase):
    def test_parallel(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            shutil.copytree(ROOT/'gpu', base/'gpu')
            build = (ROOT/'tools/android/bionic/build_gpu.sh').read_text()
            paths = re.findall(r'tools/android/bionic/gow2018-[\w-]+\.patch',build)
            self.assertTrue(paths[-1].endswith('r149.patch'))
            for path in paths:
                opts = ['--recount'] if 'parallel' in path else []
                subprocess.run(['git','apply',*opts,'--include=gpu/*',ROOT/path],cwd=base,check=True)
            core = base/'gpu/shadps4/video_core'
            vk = core/'renderer_vulkan'
            for path in core.rglob('*'):
                if path.suffix not in ('.cpp','.inc','.h'): continue
                if path.name in ('vk_pipeline_common.cpp','gow149_sets.h'): continue
                self.assertNotIn('.pushDescriptorSetKHR(',path.read_text(),str(path))
            self.assertIn('Sets149::Recycle(current_cmdbuf)',(vk/'vk_scheduler.cpp').read_text())
            self.assertIn('pull_instance149',(core.parent/'shader_recompiler/frontend/translate/translate.cpp').read_text())
            src=(vk/'vk_staging_buffer_pool.cpp').read_text()
            lease=src[src.index('template<class Retired>'):src.index('u64 RoundAllocationSize')]
            cpp = '#include <cassert>\nusing u64=unsigned long long;\n'+lease+'''
int main() {
    for(u64 current=1;current<128;++current)
    for(u64 previous=0;previous<130;++previous)
    for(u64 known=0;known<current;++known) {
        unsigned calls=0;
        bool hit=CanLease149(previous,current,[&](u64 tick){
            ++calls; assert(tick && tick<current); return tick<=known;
        });
        assert(hit==(previous==current || previous<=known));
        assert(calls==unsigned(previous>0 && previous<current));
    }
}'''
            subprocess.run(['g++','-std=c++20','-x','c++','-','-o',base/'test'],
                           input=cpp,text=True,check=True)
            subprocess.run([base/'test'],check=True)
