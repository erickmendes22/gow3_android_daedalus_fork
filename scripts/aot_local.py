#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Compile a user's linked GoW III image locally for the Android AOT runtime."""
import argparse
from bisect import bisect_left
import fcntl
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import struct
import subprocess
import sys

from patches import CUSA01715_0102_ANDROID_SHA, REFERENCE_SHA256
from prepare import load_sfo

BOOT = struct.Struct('<8s12Q')
PATCH = struct.Struct('<8sQQ')
FLAGS = ('--target', 'aarch64', '--host', 'armv8.2', '--resume-entries',
         '--no-callee-saved', '-O1', '--no-nice', '--progress', '--resume')
# These hashes are solely for migration of existing, previously compiled caches.
# They are NOT a list of admitted game executables or regions.
LEGACY_CACHE = {'01.00': REFERENCE_SHA256, '01.02': CUSA01715_0102_ANDROID_SHA}
SOURCE_FILES = ('eboot.bin', 'sce_module/libc.prx', 'sce_module/libSceFios2.prx',
                'sce_sys/param.sfo')
PREPARED_FILES = ('boot-linked.bin', 'eboot.elf', 'content.bin', 'game-source.json')
SOURCE_MARKER = 'aot-game-source.json'
CACHE_SCHEMA = 'gow3-aot-source-v2'


class CacheNotReady(ValueError):
    """The launcher must prepare the selected image before guest startup."""


def digest(path):
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def game_identity(game):
    """Identify the actual selected/merged game, independent of patch eligibility.

    The GoW3 native preparer validates the plaintext SELF, linked modules,
    imports and relocations. CUSA and APP_VER identify the cache; neither
    an executable hash nor a region/version catalogue decides admission.
    """
    values = load_sfo(game / 'sce_sys/param.sfo')
    title = values.get('TITLE_ID')
    version = values.get('APP_VER')
    if not isinstance(title, str) or not re.fullmatch(r'CUSA[0-9]{5}', title):
        raise ValueError('AOT requires a valid CUSA title ID in param.sfo')
    if not isinstance(version, str) or not re.fullmatch(r'[0-9]{2}\.[0-9]{2}', version):
        raise ValueError('AOT requires a valid APP_VER in param.sfo')
    hashes = {}
    for name in SOURCE_FILES:
        path = game / name
        if name != 'sce_sys/param.sfo':
            with path.open('rb') as stream:
                if stream.read(4) != b'O\x15=\x1d':
                    raise ValueError(f'AOT source is not a PS4 SELF: {name}')
        hashes[name] = digest(path)
    return {'title_id': title, 'app_version': version, 'eboot_sha256': hashes['eboot.bin'],
            'source_sha256': hashes}


def read_record(path):
    try:
        value = json.loads(path.read_text())
        return value if isinstance(value, dict) else {}
    except (OSError, ValueError):
        return {}


def write_record(path, value):
    tmp = path.with_suffix('.tmp')
    tmp.write_text(json.dumps(value, sort_keys=True) + '\n')
    tmp.replace(path)


def prepared_hashes(out):
    try:
        return {name: digest(out / name) for name in PREPARED_FILES}
    except OSError:
        return None


def outside_game(game, out):
    if game.resolve() in (out.resolve(), *out.resolve().parents):
        raise ValueError('AOT output must be outside the source game')


def prepare_local(args):
    """Run the existing native linker, with content-based cache invalidation.

    The older prepare marker uses only path, size and mtime. In particular,
    replacing a regional executable with identical timestamps must not let
    the AOT compiler consume an image belonging to a different revision.
    """
    outside_game(args.game, args.out)
    identity = game_identity(args.game)
    args.out.mkdir(parents=True, exist_ok=True)
    marker = args.out / SOURCE_MARKER
    with (args.out / 'aot-prepare.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        previous = read_record(marker)
        existing = prepared_hashes(args.out) if previous.get('game') == identity else None
        if existing is None or existing != previous.get('prepared'):
            marker.unlink(missing_ok=True)
            (args.out / 'game-source.json').unlink(missing_ok=True)
            print('AOT: preparing image for selected executable and modules',
                  file=sys.stderr, flush=True)
        subprocess.run([str(args.prepare), str(args.game), str(args.out)], check=True)
        checked_boot(args.out / 'boot-linked.bin')
        prepared = prepared_hashes(args.out)
        if prepared is None:
            raise ValueError('AOT native preparation did not produce all required files')
        write_record(marker, {'game': identity, 'prepared': prepared})


def checked_boot(path):
    with path.open('rb') as stream:
        magic, size, entry, segments, relocations, imports, caps, _, *tls = BOOT.unpack(
            stream.read(BOOT.size))
        modules = tls[-1]
        if (magic != b'G3PROBE5' or caps & ~1 or not 0 < size <= 512 * 1024**2 or
                not 0 <= entry < size or not 0 < segments <= 64 or
                not 0 < modules <= 16 or imports > 100_000 or relocations > 1_000_000):
            raise ValueError('Unsupported linked GoW III image')
        stream.seek(BOOT.size + 56 * modules)
        bindings, = struct.unpack('<Q', stream.read(8))
        if bindings > imports:
            raise ValueError('Invalid linked bindings')
        stream.seek(24 * bindings, os.SEEK_CUR)
        spans = [struct.unpack('<3Q', stream.read(24)) for _ in range(segments)]
        if any(start > size or length > size - start or flags & ~7
               for start, length, flags in spans):
            raise ValueError('Invalid linked segment range')
        if not any(start <= entry < start + length and flags & 1 for start, length, flags in spans):
            raise ValueError('Invalid linked entry')
        stream.seek(128 * imports, os.SEEK_CUR)
        reloc_start = stream.tell()
        image_start = reloc_start + 32 * relocations
        if path.stat().st_size != image_start + size:
            raise ValueError('Linked image length mismatch')
        return spans, image_start, reloc_start, relocations


def patched_boot(boot, patches, output):
    spans, image_start, reloc_start, relocations = checked_boot(boot)
    raw = patches.read_bytes()
    magic, base, count = PATCH.unpack_from(raw)
    if magic != b'G3PATCH2' or base != 0x400000 or count > 10000:
        raise ValueError('Unsupported GoW III patch table')
    cursor = PATCH.size
    records = []
    for _ in range(count):
        offset, size = struct.unpack_from('<2Q', raw, cursor)
        cursor += 16
        if (not 0 < size <= 4096 or cursor + size > len(raw) or
                not any(start <= offset and offset + size <= start + length
                        for start, length, _ in spans)):
            raise ValueError('Invalid AOT patch range')
        records.append((offset, raw[cursor:cursor + size]))
        cursor += size
    if cursor != len(raw):
        raise ValueError('Trailing GoW III patch data')

    # Retain the loader's rebasing for complete base-relative pointer writes.
    # Other patches directly change the same image that the compiler inspects.
    with boot.open('rb') as source:
        source.seek(reloc_start)
        raw_relocs = source.read(relocations * 32)
    ordered = sorted(struct.unpack_from('<Q', raw_relocs, i * 32)[0] for i in range(relocations))
    index = {struct.unpack_from('<Q', raw_relocs, off)[0]: off for off in range(0, len(raw_relocs), 32)}
    shutil.copyfile(boot, output)
    with output.open('r+b') as stream:
        for offset, data in records:
            first = bisect_left(ordered, max(offset - 7, 0))
            last = bisect_left(ordered, offset + len(data))
            for target in ordered[first:last]:
                reloc = index[target]
                _, kind, _, addend = struct.unpack_from('<4Q', raw_relocs, reloc)
                if kind or addend or not offset <= target <= offset + len(data) - 8:
                    raise ValueError('Patch overlaps an unsupported relocation')
                value, = struct.unpack_from('<Q', data, target - offset)
                relative = value - base
                if not any(start <= relative < start + length for start, length, _ in spans):
                    raise ValueError('Patched pointer outside the linked image')
                stream.seek(reloc_start + reloc + 16)
                stream.write(struct.pack('<Q', relative))
            stream.seek(image_start + offset)
            stream.write(data)


def verify_units(library, stats):
    with library.open('rb') as stream:
        elf = stream.read(20)
    if elf[:5] != b'\x7fELF\x02' or struct.unpack_from('<HH', elf, 16) != (3, 183):
        raise ValueError('AOT compiler did not produce an ARM64 shared library')
    meta = json.loads(library.with_suffix('.json').read_text())
    text = stats.read_text(encoding='utf-8', errors='replace')
    traps = re.search(r'units with bbr_trap \(unsupported ops\):\s*(\d+)', text)
    if (meta.get('abi_version') != 2 or meta.get('so_sha256') != digest(library) or
            int(meta.get('unit_count', 0)) <= 0 or not traps or
            'LoadMemTSO' in text or 'StoreMemTSO' in text):
        raise ValueError('Invalid AOT ABI, integrity or coverage report')
    if int(traps[1]):
        raise ValueError(f'AOT compiler left {traps[1]} units with unsupported instructions')
    return meta['unit_count']


def run_compiler(command, parent):
    if parent is None:
        subprocess.run(command, stdout=sys.stderr, stderr=sys.stderr, check=True)
        return
    if parent == 1 or os.getppid() != parent:
        raise OSError('AOT launcher is no longer running')
    with subprocess.Popen(command, stdout=sys.stderr, stderr=sys.stderr,
                          start_new_session=True) as compiler:
        while True:
            try:
                result = compiler.wait(timeout=0.5)
                if result:
                    raise subprocess.CalledProcessError(result, command)
                return
            except subprocess.TimeoutExpired:
                if os.getppid() == parent:
                    continue
                try:
                    os.killpg(compiler.pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                compiler.wait()
                raise OSError('AOT compilation cancelled')


def resume_equivalent_shards(work, native_hash, tool_inputs):
    """Import only complete, hash-checked shards for an identical native image.

    The compiler additionally validates each shard's own key and size. Never
    weaken its image/ABI/options checks to reuse changed guest instructions.
    Existing interrupted work in this key is always preferred.
    """
    candidates = []
    for other in work.parent.iterdir():
        if other == work or not other.is_dir() or not re.fullmatch(r'[0-9a-f]{64}', other.name):
            continue
        try:
            context = read_record(other / 'resume-context.json')
            report = read_record(other / 'aot-report.json')
            if context:
                if (context.get('native_sha256') != native_hash or
                        context.get('tool_inputs') != tool_inputs):
                    continue
            elif report.get('boot_sha256') != native_hash:
                continue
            candidates.append((other.stat().st_mtime_ns, other))
        except OSError:
            continue
    for _, other in sorted(candidates, reverse=True):
        try:
            with (other / 'compile.lock').open('a') as lock:
                fcntl.flock(lock, fcntl.LOCK_SH | fcntl.LOCK_NB)
                if digest(other / 'boot-native.bin') != native_hash:
                    continue
                count = 0
                for stat in other.glob('libgow3aot.so.o.*.o.stat'):
                    if not re.fullmatch(r'libgow3aot\.so\.o\.\d+\.o\.stat', stat.name):
                        continue
                    obj = stat.with_suffix('')
                    dest = work / obj.name
                    dest_stat = work / stat.name
                    if dest.exists() or dest_stat.exists() or not obj.is_file():
                        continue
                    try:
                        header = stat.read_text().splitlines()[:4]
                        if (len(header) != 4 or header[0] != 'bbr-shard 2' or
                                not re.fullmatch(r'key [0-9a-f]{32}', header[1]) or
                                not re.fullmatch(r'obj \d+', header[2]) or
                                not re.fullmatch(r'sha [0-9a-f]{64}', header[3]) or
                                obj.stat().st_size != int(header[2][4:]) or
                                digest(obj) != header[3][4:]):
                            continue
                        # Do not duplicate a large object when storage is tight.
                        if shutil.disk_usage(work).free < obj.stat().st_size + 128 * 1024**2:
                            break
                        tmp = dest.with_suffix('.resume-tmp')
                        tmp_stat = dest_stat.with_suffix('.resume-tmp')
                        try:
                            shutil.copyfile(obj, tmp)
                            shutil.copyfile(stat, tmp_stat)
                            tmp.replace(dest)
                            tmp_stat.replace(dest_stat)
                            count += 1
                        finally:
                            tmp.unlink(missing_ok=True)
                            tmp_stat.unlink(missing_ok=True)
                    except (OSError, ValueError):
                        continue
                if count:
                    print(f'AOT: seeded {count} verified equivalent-image shards for compiler resume',
                          file=sys.stderr, flush=True)
                    return count
        except (OSError, ValueError):
            continue
    return 0


def compile_local(args):
    parent = os.getppid() if args.android else None
    outside_game(args.game, args.out)
    identity = game_identity(args.game)
    version = identity['app_version']
    checked_boot(args.boot)
    compile_inputs = [args.boot, args.patches, args.compiler, *sorted(args.bundle.glob('*'))]
    input_hashes = [digest(x) for x in compile_inputs]
    if args.android:
        prepared = read_record(args.boot.parent / SOURCE_MARKER)
        if (prepared.get('game') != identity or
                not isinstance(prepared.get('prepared'), dict) or
                prepared['prepared'].get('boot-linked.bin') != input_hashes[0]):
            raise ValueError('AOT prepared image no longer matches the selected game; prepare again')
    print(f"AOT: source {identity['title_id']} {version} sha256={identity['eboot_sha256']}",
          file=sys.stderr, flush=True)
    key = hashlib.sha256(json.dumps([CACHE_SCHEMA, FLAGS, identity, input_hashes],
                                    sort_keys=True).encode()).hexdigest()
    # Preserve a previously generated cache (or an interrupted compilation)
    # only where the old policy could actually have produced these inputs.
    legacy_key = hashlib.sha256(json.dumps([FLAGS, input_hashes]).encode()).hexdigest()
    legacy = (identity['title_id'] in {'CUSA01623', 'CUSA01715'} and
              identity['eboot_sha256'] == LEGACY_CACHE.get(version) and
              (args.out / legacy_key).is_dir())
    if legacy:
        key = legacy_key
    work = args.out / key
    work.mkdir(parents=True, exist_ok=True)
    library = work / 'libgow3aot.so'
    native = work / 'boot-native.bin'
    report = work / 'aot-report.json'
    stats = work / 'compile.txt'
    with (work / 'compile.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        try:
            recorded = json.loads(report.read_text())
            ready = (recorded['profile'] == key and recorded['boot_sha256'] == digest(native) and
                     recorded['library_sha256'] == digest(library) and recorded['tso'] == 'off' and
                     (recorded.get('game') == identity or (legacy and 'game' not in recorded)))
            if ready:
                ready = verify_units(library, stats) == recorded['units']
        except (OSError, ValueError, KeyError, TypeError, AttributeError, struct.error):
            ready = False
        if not ready:
            if getattr(args, 'require_cache', False):
                raise CacheNotReady('ARM64 cache missing or changed; prepare in launcher')
            report.unlink(missing_ok=True)
            patched_boot(args.boot, args.patches, native)
            native_hash = digest(native)
            tool_inputs = [list(FLAGS), *input_hashes[2:]]
            resume_equivalent_shards(work, native_hash, tool_inputs)
            write_record(work / 'resume-context.json', {'native_sha256': native_hash,
                                                        'tool_inputs': tool_inputs})
            bb_boot = work / 'compiler-input.bin'
            shutil.copyfile(native, bb_boot)
            with bb_boot.open('r+b') as stream:
                stream.write(b'BBPROBE5')
            print('AOT: compiling locally on Android, ARM64, TSO off', file=sys.stderr, flush=True)
            try:
                run_compiler([str(args.compiler), '--boot', str(bb_boot), '--game-dir', str(args.game),
                              '--so', str(library), '--stats', str(stats), '--bundle-dir', str(args.bundle),
                              '--jobs', '2', '--shards', '64', *FLAGS], parent)
                units = verify_units(library, stats)
                status = {'profile': key, 'revision': version, 'game': identity,
                          'units': units, 'tso': 'off',
                          'boot_sha256': digest(native), 'library_sha256': digest(library)}
                write_record(report, status)
            finally:
                bb_boot.unlink(missing_ok=True)
        print(f'AOT: validated ARM64 cache {identity["title_id"]} {version}',
              file=sys.stderr, flush=True)
        print(work)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ('game', 'out'):
        parser.add_argument('--' + name, type=Path, required=True)
    for name in ('boot', 'patches', 'compiler', 'bundle'):
        parser.add_argument('--' + name, type=Path)
    parser.add_argument('--prepare', type=Path, help='run the native game-image preparer')
    parser.add_argument('--android', action='store_true')
    parser.add_argument('--require-cache', action='store_true',
                        help='validate only; never compile in the game Activity')
    args = parser.parse_args()
    if not args.prepare and not all((args.boot, args.patches, args.compiler, args.bundle)):
        parser.error('compilation requires --boot, --patches, --compiler and --bundle')
    try:
        if args.prepare:
            prepare_local(args)
        else:
            compile_local(args)
    except CacheNotReady as error:
        print(f'AOT: {error}', file=sys.stderr, flush=True)
        return 7
    except (OSError, ValueError, struct.error, subprocess.SubprocessError) as error:
        print(f'AOT: {error}', file=sys.stderr)
        return 1
    return 0


if __name__ == '__main__':
    sys.exit(main())
