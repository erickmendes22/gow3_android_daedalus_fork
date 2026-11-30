#!/usr/bin/env python3
"""Stage and verify two immutable, game-free, native-only Android runtimes.

A single launcher chooses one payload and its matching JNI presenter. No
renderer, executable, driver or guest ABI from Snapdragon is replaced.
"""
import argparse
import hashlib
import io
import json
from pathlib import Path
import tarfile
import zipfile
from validate_apk import validate_payload

ROOT = Path(__file__).resolve().parents[3]
SNAP = '46c2ca89400b0f0140bd717eabc1f02b2611f1fec436ba6c89f347194dbc0641'
MALI = '19df16747ad2ffd3feac246437894f406b7effd792d76e681b7369ba1496e542'
SNAP_PAYLOAD = 'c26c5ac254ca932609a54a69a22a71b85128a2c555810fe29de42ace4cd62019'
MALI_PAYLOAD = '968ca8cb7b667c4619df67885e5839c3f02d054417e4e22b4d835b696f2f56c1'
SNAP_COMMIT = 'a87b1894d4ddb8c424aa160bc679dd196f6313ea'
MALI_COMMIT = '13e261fbfbab83847292deb3e8af3fbf0aef2676'
LIB = 'lib/arm64-v8a/'
CPU_SHARED = [
    'gow3port/arm64/lib/libgow3cpu.so',
    'gow3port/arm64/lib/libbbcpu.so',
    'gow3port/arm64/aot/bin/libbbrecomp.so',
    'gow3port/scripts/aot_local.py',
]
PROFILE_ASSETS = {
    'assets/runtime.mali.payload': 'assets/runtime.payload',
    'assets/runtime.mali.sha256': 'assets/runtime.sha256',
    LIB+'libgow3present_mali.so': LIB+'libgow3present.so',
}

def digest(data):
    return hashlib.sha256(data).hexdigest()

def pin(path, expected):
    with path.open('rb') as f:
        actual = hashlib.file_digest(f, 'sha256').hexdigest()
    if actual != expected:
        raise ValueError(f'{path.name}: expected {expected}, got {actual}')

def payload(apk, expected):
    data = apk.read('assets/runtime.payload')
    if digest(data) != expected or apk.read('assets/runtime.sha256').decode().strip() != expected:
        raise ValueError('Pinned runtime payload mismatch')
    return data

def verify_inputs(snap, mali):
    pin(snap, SNAP)
    pin(mali, MALI)
    with zipfile.ZipFile(snap) as a, zipfile.ZipFile(mali) as b:
        s, m = payload(a, SNAP_PAYLOAD), payload(b, MALI_PAYLOAD)
        validate_payload(s,SNAP_PAYLOAD,native_only=True)
        validate_payload(m,MALI_PAYLOAD,native_only=True,application_id='com.gow3.android.bionic.malitest')
        with tarfile.open(fileobj=io.BytesIO(s),mode='r:gz') as sa, \
             tarfile.open(fileobj=io.BytesIO(m),mode='r:gz') as ma:
            for n in CPU_SHARED:
                if digest(sa.extractfile(n).read()) != digest(ma.extractfile(n).read()):
                    raise ValueError('ARM64 common runtime mismatch: '+n)
            for n in ('gow3port/arm64/bin/gow3-probe','gow3port/arm64/lib/libgow3gpu.so',
                      'gow3port/arm64/lib/libgow3present.so'):
                if digest(sa.extractfile(n).read()) == digest(ma.extractfile(n).read()):
                    raise ValueError('Expected independent renderer component: '+n)
            for source,archive in ((a,sa),(b,ma)):
                if source.read(LIB+'libgow3present.so') != archive.extractfile(
                        'gow3port/arm64/lib/libgow3present.so').read():
                    raise ValueError('JNI presenter does not match its native runtime')
        if a.read(LIB+'libbbrecomp.so') != b.read(LIB+'libbbrecomp.so'):
            raise ValueError('Shared packaged compiler differs')
    print('Both SHA-pinned native-only inputs verified, shared ARM64 ABI/compiler unchanged')

def stage(snap,mali):
    verify_inputs(snap,mali)
    assets=ROOT/'out/android-release/assets'
    jni=ROOT/'out/bionic/apk-jni/arm64-v8a'
    assets.mkdir(parents=True,exist_ok=True)
    jni.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(snap) as a, zipfile.ZipFile(mali) as b:
        for key in ('runtime.payload','runtime.sha256'):
            (assets/key).write_bytes(a.read('assets/'+key))
            (assets/('runtime.mali.'+key.split('.',1)[1])).write_bytes(b.read('assets/'+key))
        for source in (a,b):
            for name in source.namelist():
                if not name.startswith('assets/drivers/') or name.endswith('/'):
                    continue
                relative=Path(name).relative_to('assets')
                if '..' in relative.parts: raise ValueError('Unsafe driver name')
                target=assets/relative
                data=source.read(name)
                if target.is_file() and target.read_bytes()!=data:
                    raise ValueError('Refuse replacing Snapdragon driver: '+name)
                target.parent.mkdir(parents=True,exist_ok=True)
                target.write_bytes(data)
        # Expose the exact original notices before the runtime is extracted.
        notices=[]
        for label,source in (('snapdragon',a),('mali',b)):
            with tarfile.open(fileobj=io.BytesIO(source.read('assets/runtime.payload')),mode='r:gz') as archive:
                for member in archive:
                    prefix='gow3port/licenses/'
                    if not member.isfile() or not member.name.startswith(prefix):
                        continue
                    relative=Path(member.name[len(prefix):])
                    if relative.is_absolute() or '..' in relative.parts:
                        raise ValueError('Invalid license path')
                    name=Path('release-notices')/label/relative
                    target=assets/name
                    target.parent.mkdir(parents=True,exist_ok=True)
                    target.write_bytes(archive.extractfile(member).read())
                    notices.append(name.as_posix())
        (assets/'release-notices/index.txt').write_text('\n'.join(sorted(notices))+'\n',encoding='utf-8')
        for n in ('libbbrecomp.so','libgow3present.so'):
            (jni/n).write_bytes(a.read(LIB+n))
        (jni/'libgow3present_mali.so').write_bytes(b.read(LIB+'libgow3present.so'))
    print('Staged original 2010837 + original R30 as two exact payloads')

def verify(snap,mali,release):
    verify_inputs(snap,mali)
    with zipfile.ZipFile(snap) as a, zipfile.ZipFile(mali) as b, zipfile.ZipFile(release) as c:
        for n in a.namelist():
            if n.endswith('/') or not n.startswith(('assets/','lib/')) or n.startswith('assets/dexopt/'):
                continue
            if digest(a.read(n)) != digest(c.read(n)):
                raise ValueError('Snapdragon asset or native binary replaced: '+n)
        for n,original in PROFILE_ASSETS.items():
            if digest(c.read(n)) != digest(b.read(original)):
                raise ValueError('Mali original component changed: '+n)
        for n in b.namelist():
            if n.startswith('assets/drivers/') and not n.endswith('/'):
                if b.read(n)!=c.read(n):
                    raise ValueError('Mali driver asset differs: '+n)
        expected_notices={}
        for label,source in (('snapdragon',a),('mali',b)):
            with tarfile.open(fileobj=io.BytesIO(source.read('assets/runtime.payload')),mode='r:gz') as archive:
                for member in archive:
                    if member.isfile() and member.name.startswith('gow3port/licenses/'):
                        name='release-notices/'+label+'/'+member.name[len('gow3port/licenses/'):]
                        expected_notices[name]=archive.extractfile(member).read()
        actual_notices=c.read('assets/release-notices/index.txt').decode('utf-8').splitlines()
        if sorted(expected_notices)!=actual_notices:
            raise ValueError('Release notices index differs')
        for name,data in expected_notices.items():
            if c.read('assets/'+name)!=data:
                raise ValueError('Original license notice changed: '+name)
        if len(c.namelist()) != len(set(c.namelist())):
            raise ValueError('Duplicate APK entries')
        if any(n.startswith('lib/') and 'fex' in Path(n).name.lower() for n in c.namelist()):
            raise ValueError('Unexpected FEX JNI library')
    print('RELEASE_VERIFIED: every original Snapdragon asset/native library unchanged; exact Mali R30 and all drivers present')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('mode',choices=('stage','verify'))
    p.add_argument('snap',type=Path)
    p.add_argument('mali',type=Path)
    p.add_argument('release',type=Path,nargs='?')
    args=p.parse_args()
    if args.mode=='stage': stage(args.snap,args.mali)
    elif args.release is not None: verify(args.snap,args.mali,args.release)
    else: p.error('verify requires release APK')
