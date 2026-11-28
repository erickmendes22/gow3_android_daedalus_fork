"""Pinned public Bloodframe build: use supplied DLL's native SPIR-V, never fetch private DXBC."""
import sys
from pathlib import Path
root = Path(sys.argv[1])
def replace(path, old, new):
    p = root / path
    s = p.read_text()
    if old not in s:
        if new and new in s:
            return
        raise RuntimeError(f"Unexpected pinned Bloodframe source: {path}")
    p.write_text(s.replace(old, new, 1))
replace("android/CMakeLists.txt",
        "add_subdirectory(${LSFG_SRC}/thirdparty/dxbc dxbc EXCLUDE_FROM_ALL)",
        "# PanVK public build: no private DXBC dependency")
replace("android/CMakeLists.txt", "lsfg-vk-framegen pe-parse dxbc volk nativewindow log",
        "lsfg-vk-framegen pe-parse volk nativewindow log")
replace("build-android.sh", "--init -- thirdparty/dxbc thirdparty/pe-parse thirdparty/volk",
        "--init -- thirdparty/pe-parse thirdparty/volk")
replace("build-android.sh", 'cp thirdparty/dxbc/LICENSE.md "$out/licenses/bloodframe-dxbc.LICENSE"',
        '# DXBC not linked in public SPIR-V-only build')
(root / "src/extract/trans.cpp").write_text(
    '#include "extract/trans.hpp"\n#include <stdexcept>\n'
    'std::vector<uint8_t> Extract::translateShader(std::vector<uint8_t>) {\n'
    '    throw std::runtime_error("Mali Bloodframe requires Lossless.dll with native SPIR-V shaders");\n'
    '}\n')
