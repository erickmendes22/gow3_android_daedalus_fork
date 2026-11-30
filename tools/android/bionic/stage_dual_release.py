#!/usr/bin/env python3
"""Stage two pinned native-only runtimes, changing only the explicit FPS policy and presenter.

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
PRESENT_MEMBER = 'gow3port/arm64/lib/libgow3present.so'
PRESENT_DIR = ROOT/'out/release-presenters'
# Runtime-specific launch scripts retain the original independent GPU paths.
# Shared FPS policy is the only new runtime member.
def replacements(label):
    mali = label == 'mali'
    variant = ROOT/'tools/android/bionic/release_mali'
    return {
        'gow3port/run-bionic.sh': (variant/'run-bionic.sh' if mali else ROOT/'tools/android/bionic/run-bionic.sh').read_bytes(),
        'gow3port/scripts/launch_env.py': (variant/'launch_env.py' if mali else ROOT/'scripts/launch_env.py').read_bytes(),
        'gow3port/gow3.default.ini': (variant/'gow3-default.ini' if mali else ROOT/'tools/android/config/gow3-default.ini').read_bytes(),
        PRESENT_MEMBER: (PRESENT_DIR/('libgow3present_mali.so' if mali else 'libgow3present.so')).read_bytes(),
    }
NEW_MEMBERS = {'gow3port/scripts/android_fps.py': ROOT/'scripts/android_fps.py'}

def stage_runtime(original, label):
    changes = replacements(label)
    output = io.BytesIO()
    with tarfile.open(fileobj=io.BytesIO(original),mode='r:gz') as old, \
         tarfile.open(fileobj=output,mode='w:gz',compresslevel=4) as new:
        seen=set()
        for member in old:
            if member.name in NEW_MEMBERS:
                raise ValueError('Unexpected existing FPS policy member')
            if member.name in changes:
                if not member.isfile() or member.name in seen:
                    raise ValueError('Unexpected runtime replacement: '+member.name)
                data=changes[member.name]
                member.size=len(data)
                new.addfile(member,io.BytesIO(data))
                seen.add(member.name)
            else:
                new.addfile(member,old.extractfile(member) if member.isfile() else None)
        if seen != set(changes):
            raise ValueError('Missing runtime FPS components: '+str(set(changes)-seen))
        for name,path in NEW_MEMBERS.items():
            data=path.read_bytes()
            member=tarfile.TarInfo(name)
            member.mode=0o644
            member.size=len(data)
            new.addfile(member,io.BytesIO(data))
    return output.getvalue()

def tar_members(data):
    members={}
    with tarfile.open(fileobj=io.BytesIO(data),mode='r:gz') as archive:
        for member in archive:
            if member.name in members:
                raise ValueError('Duplicate runtime member: '+member.name)
            content=digest(archive.extractfile(member).read()) if member.isfile() else None
            members[member.name]=(member.mode,member.type,member.linkname,content)
    return members

def verify_runtime(original,current,label):
    old,new=tar_members(original),tar_members(current)
    changes=replacements(label)
    if set(new)!=set(old)|set(NEW_MEMBERS):
        raise ValueError('Unexpected runtime membership change: '+label)
    for name,meta in old.items():
        expected=(*meta[:3],digest(changes[name])) if name in changes else meta
        if new[name]!=expected:
            raise ValueError(label+' unexpected runtime component changed: '+name)
    for name,path in NEW_MEMBERS.items():
        if new[name]!=(0o644,tarfile.REGTYPE,'',digest(path.read_bytes())):
            raise ValueError('Incorrect new FPS policy: '+name)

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
        for label,source,prefix in (('snapdragon',a,'runtime'),('mali',b,'runtime.mali')):
            original=source.read('assets/runtime.payload')
            data=stage_runtime(original,label)
            verify_runtime(original,data,label)
            (assets/(prefix+'.payload')).write_bytes(data)
            (assets/(prefix+'.sha256')).write_text(digest(data)+'\n')
            validate_payload(data,digest(data),native_only=True,application_id=
                'com.gow3.android.bionic.malitest' if label=='mali' else 'com.gow3.android.bionic')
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
        (jni/'libbbrecomp.so').write_bytes(a.read(LIB+'libbbrecomp.so'))
        for n in ('libgow3present.so','libgow3present_mali.so'):
            (jni/n).write_bytes((PRESENT_DIR/n).read_bytes())
    print('Staged Snapdragon 2010837 and Mali R30 with only FPS scripts and their respective presenters updated')

def verify(snap,mali,release):
    verify_inputs(snap,mali)
    with zipfile.ZipFile(snap) as a, zipfile.ZipFile(mali) as b, zipfile.ZipFile(release) as c:
        exceptions={'assets/runtime.payload','assets/runtime.sha256',LIB+'libgow3present.so'}
        for n in a.namelist():
            if n in exceptions or n.endswith('/') or not n.startswith(('assets/','lib/')) or n.startswith('assets/dexopt/'):
                continue
            if digest(a.read(n)) != digest(c.read(n)):
                raise ValueError('Snapdragon asset or native binary replaced: '+n)
        for label,source,prefix,jni in (
                ('snapdragon',a,'runtime','libgow3present.so'),
                ('mali',b,'runtime.mali','libgow3present_mali.so')):
            data=c.read('assets/'+prefix+'.payload')
            if digest(data)!=c.read('assets/'+prefix+'.sha256').decode().strip():
                raise ValueError(label+' payload hash mismatch')
            verify_runtime(source.read('assets/runtime.payload'),data,label)
            if c.read(LIB+jni)!=(PRESENT_DIR/jni).read_bytes():
                raise ValueError(label+' rebuilt JNI presenter mismatch')
            with tarfile.open(fileobj=io.BytesIO(data),mode='r:gz') as arc:
                if arc.extractfile(PRESENT_MEMBER).read()!=c.read(LIB+jni):
                    raise ValueError(label+' payload/JNI presenter mismatch')
        # All R30 native GPU/CPU/probe files are verified by verify_runtime.
        # Do not silently substitute any Mali-specific driver asset.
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
    print('RELEASE_VERIFIED: original CPU/GPU/probe/compiler/drivers unchanged; only FPS policy and matching presenters differ')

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
