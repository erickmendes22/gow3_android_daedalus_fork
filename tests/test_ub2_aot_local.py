# SPDX-License-Identifier: GPL-2.0-or-later
"""Exercise region-independent AOT admission and content-addressed caches.

Synthetic SELF-like inputs and a stub compiler: no game data or Android
execution is included. The real native linker remains the source validator.
"""
import contextlib
import io
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import types
import unittest
from unittest.mock import patch

SCRIPTS = Path(__file__).resolve().parent.parent / 'scripts'
if SCRIPTS.is_dir():
    sys.path.insert(0, str(SCRIPTS))
import aot_local as aot


def sfo(title, version):
    fields = {'TITLE_ID': title, 'APP_VER': version, 'TITLE': 'God of War III Remastered'}
    keys = values = rows = b''
    for key, value in fields.items():
        raw = value.encode() + b'\0'
        rows += struct.pack('<HHIII', len(keys), 0x204, len(raw), len(raw), len(values))
        keys += key.encode() + b'\0'
        values += raw
    base = 20 + len(rows)
    return struct.pack('<4sIIII', b'\0PSF', 0x101, base, base + len(keys), len(fields)) + rows + keys + values


def boot_bytes(caps=1, flags=5, span=4096):
    return (aot.BOOT.pack(b'G3PROBE5', 4096, 16, 1, 0, 0, caps, 128, 0, 0, 0, 0, 1) +
            struct.pack('<7Q', 0, 4096, 16, 0, 0, 0, 0) + struct.pack('<Q', 0) +
            struct.pack('<3Q', 0, span, flags) + bytes(4096))


class AotLocalTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.game = root / 'game'
        self.game.mkdir()
        for path in aot.SOURCE_FILES:
            dest = self.game / path
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(b'O\x15=\x1d' + path.encode())
        self.set_game('CUSA01715', '01.00')
        self.prepared = root / 'prepared'
        self.prepared.mkdir()
        self.boot = self.prepared / 'boot-linked.bin'
        self.boot.write_bytes(boot_bytes())
        self.patches = self.prepared / 'patches.bin'
        self.patches.write_bytes(aot.PATCH.pack(b'G3PATCH2', 0x400000, 0))
        compiler = root / 'compiler'
        compiler.write_bytes(b'synthetic compiler identity')
        bundle = root / 'bundle'
        bundle.mkdir()
        (bundle / 'helper.o').write_bytes(b'helper')
        self.args = types.SimpleNamespace(game=self.game, out=root / 'cache', boot=self.boot,
                                          patches=self.patches, compiler=compiler, bundle=bundle,
                                          android=False)
        self.calls = []

    def set_game(self, title, version):
        (self.game / 'sce_sys/param.sfo').write_bytes(sfo(title, version))

    def compiler(self, command, parent):
        self.calls.append(command)
        lib = Path(command[command.index('--so') + 1])
        stats = Path(command[command.index('--stats') + 1])
        boot = Path(command[command.index('--boot') + 1])
        self.assertEqual(boot.read_bytes()[:8], b'BBPROBE5')
        self.assertEqual(command[command.index('--game-dir') + 1], str(self.game))
        self.assertEqual(command[command.index('--target') + 1], 'aarch64')
        lib.write_bytes(b'\x7fELF\x02\x01' + bytes(10) + struct.pack('<HH', 3, 183))
        lib.with_suffix('.json').write_text(json.dumps({'abi_version': 2, 'so_sha256': aot.digest(lib),
                                                       'unit_count': 7}))
        stats.write_text('units with bbr_trap (unsupported ops): 0\n')

    def compile(self):
        with patch.object(aot, 'run_compiler', side_effect=self.compiler), contextlib.redirect_stdout(io.StringIO()) as out:
            aot.compile_local(self.args)
        return Path(out.getvalue().strip())

    def test_all_regions_and_versions_use_actual_image(self):
        keys = set()
        for title, version in [('CUSA01715', '01.00'), ('CUSA01623', '01.02'),
                               ('CUSA01720', '01.01'), ('CUSA01725', '01.00'),
                               ('CUSA01740', '01.09'), ('CUSA98765', '02.00')]:
            self.set_game(title, version)
            work = self.compile()
            keys.add(work)
            record = json.loads((work / 'aot-report.json').read_text())
            self.assertEqual(record['game']['title_id'], title)
            self.assertEqual(record['revision'], version)
            self.assertEqual(record['game']['eboot_sha256'], aot.digest(self.game / 'eboot.bin'))
            self.assertEqual(record['tso'], 'off')
            self.assertEqual(self.compile(), work)
        self.assertEqual(len(keys), 6)
        self.assertEqual(len(self.calls), 6)

    def test_changed_eboot_module_and_patch_create_distinct_caches(self):
        first = self.compile()
        eboot = self.game / 'eboot.bin'
        old = eboot.stat()
        eboot.write_bytes(eboot.read_bytes()[:-1] + b'X')
        os.utime(eboot, ns=(old.st_atime_ns, old.st_mtime_ns))
        second = self.compile()
        lib = self.game / 'sce_module/libc.prx'
        lib.write_bytes(lib.read_bytes() + b'X')
        third = self.compile()
        self.patches.write_bytes(aot.PATCH.pack(b'G3PATCH2', 0x400000, 1) + struct.pack('<QQ', 128, 1) + b'X')
        fourth = self.compile()
        self.assertEqual(len({first, second, third, fourth}), 4)

    def test_invalid_source_or_boot_fails_before_compiler(self):
        self.set_game('INVALID', '01.00')
        with self.assertRaisesRegex(ValueError, 'CUSA'):
            self.compile()
        self.set_game('CUSA01715', '01.00')
        self.boot.write_bytes(boot_bytes(flags=4))
        with self.assertRaisesRegex(ValueError, 'entry'):
            self.compile()
        self.boot.write_bytes(boot_bytes(span=8192))
        with self.assertRaisesRegex(ValueError, 'segment'):
            self.compile()
        self.boot.write_bytes(boot_bytes(caps=2))
        with self.assertRaisesRegex(ValueError, 'Unsupported linked'):
            self.compile()
        self.assertEqual(self.calls, [])
        self.boot.write_bytes(boot_bytes(caps=0))
        self.compile()
        self.assertEqual(len(self.calls), 1)

    def test_game_gate_never_compiles_and_missing_inputs_resume_in_launcher(self):
        self.args.require_cache = True
        with self.assertRaises(aot.CacheNotReady):
            self.compile()
        self.assertEqual(self.calls, [])
        self.args.require_cache = False
        work = self.compile()
        self.args.require_cache = True
        self.assertEqual(self.compile(), work)
        self.assertEqual(len(self.calls), 1)
        self.patches.write_bytes(aot.PATCH.pack(b'G3PATCH2', 0x400000, 1) +
                                 struct.pack('<QQ', 128, 1) + b'X')
        with self.assertRaises(aot.CacheNotReady):
            self.compile()
        self.assertEqual(len(self.calls), 1)
        self.args.require_cache = False
        changed = self.compile()
        self.assertNotEqual(changed, work)
        self.assertEqual(len(self.calls), 2)
        self.args.require_cache = True
        self.assertEqual(self.compile(), changed)
        self.assertEqual(len(self.calls), 2)

    def test_equivalent_shards_only(self):
        root = self.args.out
        source = root / ('a' * 64)
        target = root / ('b' * 64)
        source.mkdir(parents=True)
        target.mkdir()
        native = source / 'boot-native.bin'
        native.write_bytes(b'image')
        img = aot.digest(native)
        tool = [['flags'], 'compiler', 'bundle']
        aot.write_record(source / 'resume-context.json',
                         {'native_sha256': img, 'tool_inputs': tool})
        obj = source / 'libgow3aot.so.o.000.o'
        obj.write_bytes(b'object')
        stat = obj.with_suffix('.o.stat')
        stat.write_text('bbr-shard 2\nkey ' + 'f'*32 + '\nobj 6\nsha ' + aot.digest(obj) + '\n')
        self.assertEqual(aot.resume_equivalent_shards(target, 'changed-image', tool), 0)
        self.assertEqual(aot.resume_equivalent_shards(target, img, [['changed-flags']]), 0)
        self.assertEqual(aot.resume_equivalent_shards(target, img, tool), 1)
        self.assertEqual((target / obj.name).read_bytes(), b'object')
        self.assertEqual((target / stat.name).read_bytes(), stat.read_bytes())
        self.assertEqual(aot.resume_equivalent_shards(target, img, tool), 0)

    def test_cache_coverage_revalidated(self):
        work = self.compile()
        (work / 'compile.txt').write_text('units with bbr_trap (unsupported ops): 1\n')
        self.assertEqual(self.compile(), work)
        self.assertEqual(len(self.calls), 2)
        (work / 'compile.txt').write_text('units with bbr_trap (unsupported ops): 0\nLoadMemTSO\n')
        self.assertEqual(self.compile(), work)
        self.assertEqual(len(self.calls), 3)

    def test_preparation_content_marker_and_android_compile(self):
        args = types.SimpleNamespace(game=self.game, out=self.prepared, prepare=Path('/synthetic/prepare'))
        rebuilt = []
        def prepare(command, check):
            if not (self.prepared / 'game-source.json').exists():
                rebuilt.append(True)
                self.boot.write_bytes(boot_bytes())
                (self.prepared / 'eboot.elf').write_bytes(b'elf')
                (self.prepared / 'content.bin').write_bytes(b'content')
                (self.prepared / 'game-source.json').write_text('{}')
        with patch.object(aot.subprocess, 'run', side_effect=prepare):
            aot.prepare_local(args)
            aot.prepare_local(args)
            self.assertEqual(len(rebuilt), 1)
            eboot = self.game / 'eboot.bin'
            old = eboot.stat()
            eboot.write_bytes(eboot.read_bytes()[:-1] + b'Y')
            os.utime(eboot, ns=(old.st_atime_ns, old.st_mtime_ns))
            self.args.android = True
            with self.assertRaisesRegex(ValueError, 'no longer matches'):
                self.compile()
            aot.prepare_local(args)
            self.assertEqual(len(rebuilt), 2)
            self.boot.write_bytes(boot_bytes(caps=0))
            with self.assertRaisesRegex(ValueError, 'no longer matches'):
                self.compile()
            aot.prepare_local(args)
            self.assertEqual(len(rebuilt), 3)
            self.compile()
        self.assertEqual(len(self.calls), 1)


if __name__ == '__main__':
    unittest.main()
