import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
VK = ROOT / "gpu/shadps4/video_core/renderer_vulkan"


class R111(unittest.TestCase):
    def test_spatial_selection(self):
        script = (ROOT / "tools/android/bionic/run-bionic.sh").read_text()
        block = script[script.index("low=$(setting gow2018_low)"):script.index("fog=$(setting gow2018_fog_off)")]
        for res, size in [('720p','1280x720'),('540p','960x540'),('480p','854x480'),('424p','754x424'),
                          ('360p','640x360'),('native','1920x1080')]:
            for enabled in ['0','1']:
                output = subprocess.check_output(['sh','-c',
                    'setting() { echo "$toggle"; }\n' + block + '\necho "${GOW111_NO_TAA:-off}"'],
                    env=dict(os.environ, toggle=enabled, resolution=res, GOW111_NO_TAA="stale"),
                    text=True)
                self.assertEqual(output.splitlines()[-1],size if enabled=='1' else 'off')

    def test_offline_control(self):
        src = (VK / "vk_presenter.cpp").read_text()
        start = src.index('const bool offline111')
        block = src[start:src.index('\n    }',src.index('std::_Exit(complete',start))+6]
        block = block.replace('milliseconds(500)','milliseconds(2)')
        shim = r"""
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
using u32=unsigned;
namespace Gow3Overlay { void SetLoading(bool,u32,u32){} }
int shown=0;
void PresentLoadingFrame(){++shown;}
struct Fake {
    std::string mode;
    struct Result {bool profile_compatible; u32 loaded,total;};
    Fake& GetPipelineCache(){return *this;}
    template<class Progress> Result WarmUp(Progress p){
        p(1,2);
        if(mode=="stall" || mode=="cancel")
            std::this_thread::sleep_for(std::chrono::seconds(4));
        p(2,2);
        if(mode=="empty") return {true,0,0};
        return {mode!="bad",mode=="partial"?1u:2u,2};
    }
    bool Sync(bool publish){
        if(publish!=(mode=="ok" || mode=="fail") || shown) std::_Exit(42);
        return publish && mode!="fail";
    }
};
int main(int argc,char** argv){
    Fake fake{argv[1]}; auto rasterizer=&fake;
    Gow112::Watch();
    if(fake.mode=="init") std::this_thread::sleep_for(std::chrono::seconds(4));
"""
        with tempfile.TemporaryDirectory() as folder:
            tmp = Path(folder)
            exe = tmp / "test"
            subprocess.run([os.getenv("CXX","c++"),"-std=c++20","-pthread","-x","c++","-","-o",exe],
                           text=True,input=(VK/"gow112_offline.h").read_text().replace("#pragma once","").replace("milliseconds(500)","milliseconds(2)")+shim+block+"\nreturn shown==1?0:43;}",check=True)
            for mode, code, status in [('ok',0,'complete'),('fail',5,'save-failed'),
                    ('empty',5,'empty-or-incompatible'),('bad',5,'empty-or-incompatible'),
                    ('partial',5,'partial'),('init',79,None),('stall',79,None),('cancel',80,None),('game',0,None)]:
                result = tmp / mode
                stop = tmp / 'stop'
                if mode=='cancel':
                    stop.touch()
                env = dict(os.environ,GOW3_PRECOMPILE_ONLY="1",GOW111_CANCEL=str(stop),
                           GOW3_PRECOMPILE_RESULT=str(result))
                if mode=='game':
                    del env['GOW3_PRECOMPILE_ONLY']
                run = subprocess.run([exe,mode],env=env,capture_output=True,timeout=3)
                self.assertEqual(run.returncode,code,(mode,run.stderr))
                if status:
                    self.assertEqual(result.read_text().splitlines()[0],"status="+status)
                else:
                    self.assertFalse(result.exists())
