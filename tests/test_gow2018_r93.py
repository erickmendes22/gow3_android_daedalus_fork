"""Exercise the actual deferred-download gate with counted locks."""
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
TC = Path("gpu/shadps4/video_core/texture_cache/texture_cache.cpp")


@unittest.skipUnless(shutil.which("g++") and shutil.which("git"), "needs C++20 and git")
class DownloadGate(unittest.TestCase):
    def test_download_and_retirement(self):
        with tempfile.TemporaryDirectory() as where:
            folder = Path(where)
            files = [TC, TC.with_suffix(".h")]
            (folder / TC).parent.mkdir(parents=True)
            for name in files:
                shutil.copyfile(ROOT / name, folder / name)
            for patch in sorted((ROOT / "tools/android/bionic").glob("gow2018-*.patch")):
                subprocess.run(["git", "apply", *(["--recount"] if "parallel" in patch.name else []),
                                *["--include=" + str(f) for f in files], patch], cwd=folder, check=True)
            source, header = [(folder / name).read_text() for name in files]
            self.assertIn("const bool readback_linear_images;", header)
            self.assertEqual(source.count("download_images.emplace("), 2)
            self.assertEqual(len(re.findall(
                r"if \(readback_linear_images && [^{}]+\) \{\s*"
                r"std::unique_lock lk\{download_images_mutex\};\s*download_images.emplace\(",
                source)), 2)
            self.assertNotRegex(source, r"download_images\.(insert|merge|swap)\(")
            start = source.index("bool has_new_downloads = false;")
            gate = source[start:source.index("scheduler.WaitHostCopies();", start)]
            (folder / "gate.cpp").write_text("""
#include <atomic>
#include <cassert>
#include <mutex>
#include <vector>
struct Count {
    int hits=0;
    bool held=false;
    void lock(){assert(!held);held=true;++hits;}
    void unlock(){assert(held);held=false;}
};
struct Cache {
    const bool readback_linear_images;
    std::atomic<bool> has_pending_readbacks;
    Count download_images_mutex,readback_mutex;
    std::vector<int> download_images;
    int processed=0,retired=0;
    void RetireReadbacks(){
        assert(readback_mutex.held && !download_images_mutex.held);
        ++retired;
    }
    void process(){
""" + gate + """
        assert(!download_images_mutex.held && !readback_mutex.held);
        ++processed;
    }
};
int main(){
    for(bool enabled:{false,true}) for(bool pending:{false,true})
    for(bool queued:{false,true}){
        Cache c{enabled,pending};
        const bool fresh=enabled && queued;
        if(fresh)c.download_images.push_back(1);
        c.process();
        assert(c.processed==fresh && c.retired==(pending && !fresh));
        assert(c.download_images_mutex.hits==enabled && c.readback_mutex.hits==c.retired);
        assert(!c.download_images_mutex.held && !c.readback_mutex.held);
    }
}
""")
            subprocess.run(["g++", "-std=c++20", "-O2", "gate.cpp", "-o", "gate"],
                           cwd=folder, check=True)
            subprocess.run(["./gate"], cwd=folder, check=True)

    def test_compute_binding_boundaries(self):
        renderer = TC.parents[1] / "renderer_vulkan"
        files = [renderer / f for f in ("vk_rasterizer.cpp", "vk_scheduler.h", "vk_scheduler.cpp")]
        with tempfile.TemporaryDirectory() as where:
            folder = Path(where)
            (folder / renderer).mkdir(parents=True)
            for name in files:
                shutil.copyfile(ROOT / name, folder / name)
            for patch in sorted((ROOT / "tools/android/bionic").glob("gow2018-*.patch")):
                subprocess.run(["git", "apply", *(["--recount"] if "parallel" in patch.name else []),
                                *["--include=" + str(f) for f in files], patch], cwd=folder, check=True)
            raster, header, scheduler = [(folder / name).read_text() for name in files]
            indirect = raster[raster.index("void Rasterizer::DispatchIndirectRecord"):]
            self.assertLess(indirect.index("scheduler.EndRendering();"), indirect.index("cmdbuf.bindPipeline"))
            end = scheduler[scheduler.index("void Scheduler::EndRendering()"):]
            self.assertLess(end.index("gow_compute = nullptr;"), end.index("if (!is_rendering)"))
            method = header[header.index("bool NeedGowCompute("):].split("\n    }", 1)[0] + "\n    }"
            call = raster[raster.index("scheduler.NeedGowCompute(handle,"):].split(";", 1)[0]
            (folder / "bind.cpp").write_text("""
#include <cstdio>
#include <cassert>
#include <vector>
namespace vk { using Pipeline = void*; }
namespace FrameCapture { bool active=false; bool Active(){return active;} }
struct Scheduler {
    vk::Pipeline gow_compute{};
    unsigned gow_cs_reused{},gow_cs_seen{};
""" + method + """
};
int main(){
    Scheduler scheduler;
    struct { unsigned pgm_hash; std::vector<int> images; } cs{};
    struct { bool trace=false; } probe17;
    std::vector<int> bound_images;
    int a,b;
    auto bind=[&](void* handle){return """ + call + """;};
    for(unsigned hash:{0x4cce254eu,0x5c8ee5e0u,0x7e5599a1u}){
        cs.pgm_hash=hash;
        assert(bind(&a) && !bind(&a) && bind(&b) && !bind(&b));
        cs.images.push_back(1);
        assert(bind(&b) && bind(&b));
        cs.images.clear();
        assert(bind(&b) && !bind(&b));
        bound_images.push_back(1);
        assert(bind(&b) && bind(&b));
        bound_images.clear();
        probe17.trace=true;
        assert(bind(&b) && bind(&b));
        probe17.trace=false;
        FrameCapture::active=true;
        assert(bind(&b) && bind(&b));
        FrameCapture::active=false;
        assert(bind(&b) && !bind(&b));
        cs.pgm_hash=0;
        assert(bind(&b) && bind(&b));
    }
}
""")
            subprocess.run(["g++", "-std=c++20", "-O2", "bind.cpp", "-o", "bind"],
                           cwd=folder, check=True)
            subprocess.run(["./bind"], cwd=folder, check=True)
