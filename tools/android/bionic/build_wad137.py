"""Build an isolated offline reader from the same GCN decoder as the renderer."""
from pathlib import Path
import subprocess, sys, tempfile
gpu=Path('gpu/shadps4')
frontend=gpu/'shader_recompiler/frontend'
with tempfile.TemporaryDirectory() as d:
    root=Path(d)
    for name in ['common','magic_enum','core/libraries/kernel']:
        (root/name).mkdir(parents=True)
    (root/'common/assert.h').write_text('''#pragma once
#include <array>
#include <algorithm>
#include <bit>
#include <optional>
#include <utility>
#include <cstddef>
#include <ranges>
#include <type_traits>
#define ASSERT_MSG(x,...) do {if (!(x)) throw 1;} while(0)
#define UNREACHABLE_MSG(...) throw 1
#define UNREACHABLE() throw 1
#define LOG_WARNING(...)
#define LOG_ERROR(...)
''')
    (root/'magic_enum/magic_enum.hpp').write_text('#pragma once\nnamespace magic_enum::customize {template<class T> struct enum_range;}\n')
    (root/'core/libraries/kernel/process.h').touch()
    # Reject invalid table indices in untrusted WAD contents.
    (root/'format.cpp').write_text((frontend/'format.cpp').read_text().replace('[opcode]', '.at(opcode)'))
    dest=Path(sys.argv[2])
    dest.parent.mkdir(parents=True,exist_ok=True)
    subprocess.run([sys.argv[1],'-std=c++20','-O2','-fno-strict-aliasing', '-I'+d,'-I'+str(gpu),
        str(frontend/'decode.cpp'),str(root/'format.cpp'), 'tools/android/bionic/wad137.cpp',
        '-o',str(dest),*sys.argv[3:]],check=True)
