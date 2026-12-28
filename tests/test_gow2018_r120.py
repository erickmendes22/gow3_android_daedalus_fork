"""Exercise production cleanup and the guarded synchronous hit path on a CPU."""
from pathlib import Path
import subprocess
import tempfile
import unittest

GPU = Path(__file__).resolve().parents[1]/'gpu/shadps4'
VK = GPU/'video_core/renderer_vulkan'


def run_cpp(text):
    with tempfile.TemporaryDirectory() as d:
        exe = Path(d)/'case'
        subprocess.run(['g++', '-std=c++20', '-O2', '-I', VK, '-I', GPU, '-x', 'c++',
                        '-', '-o', exe], input=text, text=True, check=True)
        subprocess.run([exe], check=True, timeout=20)


class Regression120(unittest.TestCase):
    def test_retention_and_pressure(self):
        run_cpp(r"""
#include <cassert>
#include "gow116_memory.h"
int main(){
    Gow116::Recent recent;
    for (unsigned s=6400; s<8000; ++s) {
        const auto tick=9*s;
        const auto limit=recent.smooth(s,tick,650,800);
        if (s>=6912) assert(limit==9*((s/8)*8-512));
        assert(recent.quota()==5);
        for(unsigned i=0;i<12;i++) recent.record();
        assert(recent.quota()==0);
        assert(recent.smooth(s,tick+1,750,800)==tick+1);
        assert(recent.quota()==0);
    }
    assert(recent.smooth(9000,81000,650,800)==81000);
}
""")

    def test_eligible_images_behind_pinned_prefix(self):
        source = (GPU/'video_core/texture_cache/texture_cache.cpp').read_text()
        start = source.index('    static const bool keep116')
        end = source.index('    // gow3: evictions under memory pressure', start)
        loop = source[start:end].replace('std::chrono::duration_cast<Slice>(elapsed).count()', 'slice')
        fixture = Path(__file__).with_name('gow120_gc.cpp.in').read_text()
        run_cpp(fixture.replace('#include "gc.inc"', loop))

    def test_direct_lookup_equivalence(self):
        source = (GPU/'shader_recompiler/specialization.h').read_text()
        source = source[source.index('namespace Shader {'):]
        # Isolate the non-fetch, non-tessellation constructor for PS and CS.
        source = source[:source.index('        fetch_shader_data = Gcn::ParseFetchShader')] + \
                 source[source.index('        u32 binding{};\n        ForEachSharp'):]
        source = source[:source.index('        // Initialize runtime_info')] + \
                 source[source.index('    }\n\n    void ForEachSharp'):]
        source = source[:source.index('    void Serialize')] + '};\n}\n'
        fixture = Path(__file__).with_name('gow120_lookup.cpp.in').read_text()
        run_cpp(fixture.replace('#include HEADER', source))
