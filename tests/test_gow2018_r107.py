import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT/'gpu/shadps4/video_core/renderer_vulkan'


class R107(unittest.TestCase):
    def test_required_pipeline_policy(self):
        script = (ROOT/'tools/android/bionic/run-bionic.sh').read_text()
        start = script.index('export GOW3_BACKGROUND_WARMUP=0')
        policy = script[start:script.index('if [ "$action" = precompile ]; then', start)]
        source = (VK/'vk_pipeline_cache.cpp').read_text()
        start = source.index('bool PipelineCache::AsyncCompilation() const')
        method = source[start:source.index('\n}', start)+2]
        self.assertIn('const bool compile_async = AsyncCompilation() &&',source)
        self.assertIn('if (AsyncCompilation() && !sel.regs->stage_enable.hs_en',source)
        harness = """
#include <atomic>
#include <cstdlib>
#include <cassert>
struct Gow3Settings {
    std::atomic<bool> async_shaders{true};
    static Gow3Settings& Get() { static Gow3Settings s; return s; }
};
struct PipelineCache { bool compiler=true; bool AsyncCompilation() const; };
""" + method + """
int main(int argc, char** argv) {
    const bool game = argv[1][0]=='g';
    PipelineCache c;
    for(bool value:{false,true}) {
        Gow3Settings::Get().async_shaders=value;
        assert(c.AsyncCompilation()==(!game && value));
    }
    c.compiler=false;
    assert(!c.AsyncCompilation());
}
"""
        with tempfile.TemporaryDirectory() as tmp:
            exe=Path(tmp)/'policy'
            subprocess.run(['g++','-std=c++20','-include','initializer_list','-x','c++','-','-o',exe],
                           input=harness,text=True,check=True)
            for action in ('game','precompile'):
                subprocess.run(['sh','-eu','-c',policy+'\n"$exe" "$action"'],
                               env=dict(os.environ,action=action,key='test',exe=str(exe)),check=True)

    def test_input_before_dispatch(self):
        s = (VK/'gow2018_fsr.inc').read_text()
        self.assertLess(s.index('"input"'), s.index('ffxVkPortableUpscaleContextRecordDispatch'))
        self.assertLess(s.index('ffxVkPortableUpscaleContextRecordDispatch'), s.index('"fsr31"'))
        seq = ['auto rgbLayout = general', 'barrier(rgb,general,src', '"input"',
               'rgbLayout = src', 'transition109(rgb,rgbLayout,general,vk::AccessFlagBits2::eShaderRead)',
               'transition109(output,undefined,general,vk::AccessFlagBits2::eShaderWrite)',
               '.imageMemoryBarrierCount=2,.pImageMemoryBarriers=transitions109.data()',
               'ffxVkPortableUpscaleContextRecordDispatch']
        offsets = [s.index(item) for item in seq]
        self.assertEqual(offsets, sorted(offsets))
