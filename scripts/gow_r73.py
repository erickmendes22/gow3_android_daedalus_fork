"""Private per-profile R73 generations. The shell owns the open lock across execs."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import sys
import tempfile

TITLE = 'CUSA07408'
SUPPORTED = {TITLE, 'CUSA07410', 'CUSA07411', 'CUSA07412'}
POLICY = 'r73-offline-v1'


def atomic(path, text):
    tmp = path.with_name(path.name + '.tmp')
    with tmp.open('w') as out:
        out.write(text)
        out.flush()
        os.fsync(out.fileno())
    os.replace(tmp, path)
    fd = os.open(path.parent, os.O_RDONLY)
    try:
        os.fsync(fd)
    finally:
        os.close(fd)


def digest(path):
    h = hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda: f.read(1048576), b''):
            h.update(block)
    return h.hexdigest()


def recipes(root, title=TITLE):
    if title not in SUPPORTED:
        raise ValueError('invalid cache title')
    return root / 'runtime' / 'cache' / title


def slot(root, title=TITLE):
    files = list((recipes(root, title) / 'driver-v1').glob('*/0.bin'))
    if len(files) != 1:
        raise ValueError('missing or ambiguous primary cache')
    f = files[0]
    if f.is_symlink() or not 80 < f.stat().st_size <= 48 + (128 << 20):
        raise ValueError('invalid slot size')
    with f.open('rb') as inp:
        magic, vendor, device, driver, uuid, size, _ = struct.unpack('<4I16sQQ', inp.read(48))
        header, version, vid, did, cache_uuid = struct.unpack('<4I16s', inp.read(32))
    # DriverCacheFile also verifies the payload checksum and current Vulkan identity.
    if (magic != 0x31434447 or size + 48 != f.stat().st_size or
            not 32 <= header < size or version != 1 or
            (vid, did, cache_uuid) != (vendor, device, uuid)):
        raise ValueError('invalid Vulkan header')
    return dict(sha=digest(f), vendor=vendor, device=device, driver=driver, uuid=uuid.hex(),
                profile=digest(recipes(root, title) / 'profile.bin'))


def current(home, title=TITLE):
    for name in ('active', 'previous'):
        ref = home / name
        if not ref.is_file():
            continue
        try:
            generation = ref.read_text().strip()
            if not re.fullmatch(r'gen-[a-z0-9_]+', generation):
                raise ValueError('invalid reference')
            path = home / generation
            if path.is_symlink() or (path/'booting').exists() or (path/'failed').exists():
                raise ValueError('incomplete boot or failed restore')
            manifest = json.loads((path/'manifest').read_text())
            if manifest['profile_id'] != home.name or manifest['slot'] != slot(path, title):
                raise ValueError('cache changed')
            if sum(1 for _ in recipes(path, title).glob('*.key')) < manifest['count']:
                raise ValueError('missing recipes')
            return path
        except (OSError, ValueError, KeyError, TypeError) as err:
            print('GOW123 rollback', name, err, file=sys.stderr)
            ref.unlink(missing_ok=True)
    return None


def begin(home, legacy, action, title=TITLE):
    prior = current(home, title)
    if action == 'game':
        if prior:
            atomic(prior/'booting', 'pending')
        return prior
    for stale in home.glob('gen-*'):
        if (stale/'building').is_file() and not stale.is_symlink():
            shutil.rmtree(stale)
    donor = recipes(prior or legacy, title)
    if not any(donor.glob('*.key')):
        # Let the standard cache seed from compatible buckets or compile the
        # renderer's built-in pipelines without creating an empty generation.
        return None
    dest = Path(tempfile.mkdtemp(prefix='gen-', dir=home))
    (dest/'building').touch()
    atomic(dest/'title', title)
    target = recipes(dest, title)
    target.mkdir(parents=True)
    (dest/'mesa').mkdir()
    if prior and os.getenv('GOW137_INCREMENTAL') == '1':
        # Only import the primary of a verified offline generation. Never
        # restore unverified gameplay state into the serial IR3 search.
        src, = (donor/'driver-v1').glob('*/0.bin')
        dst = target / src.relative_to(donor)
        dst.parent.mkdir(parents=True)
        shutil.copyfile(src, dst)
        if digest(dst) != slot(prior, title)['sha']:
            raise ValueError('offline primary changed')
        atomic(dest/'seed137', 'verified')
    if donor.is_dir():
        for src in donor.iterdir():
            if src.name != 'profile.bin' and src.suffix not in ('.meta','.spv','.key'):
                continue
            if src.is_symlink() or not src.is_file() or not src.stat().st_size:
                raise ValueError('invalid recipe')
            shutil.copyfile(src, target/src.name)
    print('GOW123 donor', (prior.name if prior else 'legacy'), 'keys',
          sum(1 for _ in target.glob('*.key')), file=sys.stderr)
    return dest


def promote(dest, result):
    home = dest.parent
    if not (dest/'building').is_file():
        raise ValueError('not a pending generation')
    title = (dest/'title').read_text()
    report = dict(line.split('=',1) for line in result.read_text().splitlines())
    n = int(report['total'])
    if (report['status'] != 'complete' or n <= 0 or n != int(report['loaded']) or
            n != sum(1 for _ in recipes(dest, title).glob('*.key')) or not (dest/'saved').is_file()):
        raise ValueError('incomplete offline result')
    manifest = dict(profile_id=home.name, count=n, slot=slot(dest, title))
    atomic(dest/'manifest', json.dumps(manifest))
    old = current(home, title)
    if old:
        atomic(home/'previous', old.name)
    cancel = os.getenv('GOW111_CANCEL')
    if cancel and Path(cancel).exists():
        raise SystemExit(80)
    (dest/'building').unlink()
    atomic(home/'active', dest.name)
    print('GOW123 published', dest.name, 'keys', n, 'uuid', manifest['slot']['uuid'],
          file=sys.stderr)
    # Only retire our own completed generations after a successful switch.
    for p in home.glob('gen-*'):
        if p not in (old, dest) and not p.is_symlink() and (p/'manifest').is_file():
            shutil.rmtree(p, ignore_errors=True)


def main():
    if sys.argv[1] == 'wad137':
        import subprocess, fcntl
        from prepare import read_sfo
        _, _, action, game, base, helper = sys.argv
        sfo=read_sfo(Path(game)/'sce_sys/param.sfo') or {}
        title=sfo.get('TITLE_ID')
        if title not in SUPPORTED:
            return
        key=hashlib.sha256(json.dumps([title,sfo.get('APP_VER'),digest(Path(helper))]).encode()).hexdigest()
        folder=Path(base)/'wad137'/key
        folder.mkdir(parents=True,exist_ok=True)
        with (folder/'lock').open('a') as lock:
            fcntl.flock(lock,fcntl.LOCK_EX|fcntl.LOCK_NB)
            data=folder/'stages'
            manifest=folder/'sha'
            if action=='precompile':
                source=Path(game)
                for part in ('exec','wad','orbis_le'):
                    source=next(x for x in source.iterdir() if x.name.lower()==part)
                stamps=sorted((f.name,st.st_size,st.st_mtime_ns) for f in source.iterdir()
                              if f.suffix.lower()=='.wad' and (st:=f.stat()))
                tag=hashlib.sha256(json.dumps(stamps).encode()).hexdigest()
                meta=folder/'sources'
                if data.is_file() and manifest.is_file() and meta.is_file():
                    fields=meta.read_text().split()
                    if len(fields)==3 and fields[0]==tag and fields[1]==manifest.read_text()==digest(data):
                        print(int(fields[2]))
                        return
                n=int(subprocess.check_output([helper,game,str(data)],text=True))
                if not 0<n<=32768:
                    raise ValueError('invalid WAD count')
                sha=digest(data)
                atomic(manifest,sha)
                atomic(meta,f'{tag} {sha} {n}')
                print(n)
            elif data.is_file() and manifest.is_file() and data.stat().st_size<=192<<20 and digest(data)==manifest.read_text():
                print(data)
        return
    if sys.argv[1] == 'publish':
        promote(Path(sys.argv[2]), Path(os.environ['GOW3_PRECOMPILE_RESULT']))
        return
    from prepare import read_sfo
    action, game, root = sys.argv[1:]
    sfo = read_sfo(Path(game)/'sce_sys/param.sfo') or {}
    title = sfo.get('TITLE_ID')
    if title not in SUPPORTED:
        return
    import fcntl
    # This descriptor belongs to the parent shell. A crash releases the lock.
    fcntl.flock(0, fcntl.LOCK_EX | fcntl.LOCK_NB)
    legacy = Path(root)
    options = [os.getenv(k,'') for k in ('GOW111_NO_TAA','GOW62_ANISO_CAP',
               'GOW62_MIP_BIAS','GOW2018_SINGLE_MIP','GOW2018_HDR_PIPELINE')]
    # Keep existing US profiles. EU updates must never restore US pipelines.
    if title != TITLE:
        options.append(sfo.get('APP_VER', ''))
    identity = hashlib.sha256(json.dumps([POLICY,legacy.name,title,options]).encode()).hexdigest()
    home = legacy/'r73'/identity
    home.mkdir(parents=True, exist_ok=True)
    path = begin(home, legacy, action, title)
    if path:
        print(path)


if __name__ == '__main__':
    main()
