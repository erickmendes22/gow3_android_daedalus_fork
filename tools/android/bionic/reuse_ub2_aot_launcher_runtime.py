#!/usr/bin/env python3
"""Repackage the exact tested 2010836 native binaries for launcher/AOT script-only changes.

The base artifact is pinned by commit and APK SHA-256. Native changes force the
full build instead; a different embedded executable or library is never reused.
"""
import argparse
import hashlib
import io
from pathlib import Path
import tarfile
import zipfile

ROOT = Path(__file__).resolve().parents[3]
BASE = '2ae1b401f77ac97d2319161206e2cd8cf79ff375'
APK_SHA = 'f7beb3705b922e75031e54b9264dd7edb705d9725b6c705afc4210340235a8db'
REPLACE = {
    'gow3port/run-bionic.sh': 'tools/android/bionic/run-bionic.sh',
    'gow3port/scripts/aot_local.py': 'scripts/aot_local.py',
    'gow3port/scripts/launch_env.py': 'scripts/launch_env.py',
}
JAVA = 'android-launcher/app/src/main/java/'
ALLOWED = set(REPLACE.values()) | {
    JAVA + name for name in (
        'com/gow3/android/MainActivity.kt',
        'com/gow3/android/ui/LauncherScreen.kt',
        'com/gow3/android/feature/home/HomeScreen.kt',
        'com/gow3/android/feature/home/FrameGenerationCard.kt',
        'ro/cobrabm/fexdroid/GameActivity.java',
        'ro/cobrabm/fexdroid/UiText.java',
        'ro/cobrabm/fexdroid/Arm64Progress.java',
        'ro/cobrabm/fexdroid/Arm64Preparation.java',
    )
} | {
    'android-launcher/app/src/main/res/values/strings.xml',
    'android-launcher/app/src/main/res/values-pt-rBR/strings.xml',
    'android-launcher/app/src/main/res/values-zh-rCN/strings.xml',
    'android-launcher/app/build.gradle.kts',
    '.github/workflows/gow3-ub2-aot-launcher-fix.yml',
    'tests/test_ub2_aot_local.py',
    'tests/test_ub2_aot_launcher_gate.py',
    'tests/Arm64ProgressTest.java',
    'tools/android/bionic/reuse_ub2_aot_launcher_runtime.py',
    'docs/UB2_ARM64_INLINE_2010837.md',
}

def digest(data):
    return hashlib.sha256(data).hexdigest()

def eligible(parent, changed):
    return parent == BASE and bool(changed) and set(changed) <= ALLOWED

def check_base(apk):
    actual = digest(apk.read_bytes())
    if actual != APK_SHA:
        raise ValueError(f'2010836 base APK hash mismatch: expected {APK_SHA}, actual {actual}')
    print(f'Verified pinned 2010836 APK SHA-256: {actual}')
    if (apk.parent / 'source-commit.txt').read_text().strip() != BASE:
        raise ValueError('2010836 base source commit mismatch')

def payload(apk):
    data = apk.read('assets/runtime.payload')
    if digest(data) != apk.read('assets/runtime.sha256').decode().strip():
        raise ValueError('Runtime payload digest mismatch')
    return data

def stage(apk):
    check_base(apk)
    assets = ROOT / 'out/android-release/assets'
    jni = ROOT / 'out/bionic/apk-jni/arm64-v8a'
    assets.mkdir(parents=True, exist_ok=True)
    jni.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(apk) as src:
        original = payload(src)
        with tarfile.open(fileobj=io.BytesIO(original), mode='r:gz') as old, \
             tarfile.open(assets/'runtime.payload', 'w:gz', compresslevel=4) as out:
            seen = set()
            for member in old:
                if member.name in REPLACE:
                    if not member.isfile() or member.name in seen:
                        raise ValueError('Invalid replaced runtime member: ' + member.name)
                    data = (ROOT/REPLACE[member.name]).read_bytes()
                    member.size = len(data)
                    out.addfile(member, io.BytesIO(data))
                    seen.add(member.name)
                else:
                    out.addfile(member, old.extractfile(member) if member.isfile() else None)
            if seen != set(REPLACE):
                raise ValueError('Missing runtime scripts: '+str(set(REPLACE)-seen))
        for name in src.namelist():
            if name.startswith('assets/drivers/') and not name.endswith('/'):
                relative = Path(name).relative_to('assets')
                if '..' in relative.parts: raise ValueError('Invalid driver path')
                target = assets/relative
                target.parent.mkdir(parents=True, exist_ok=True)
                target.write_bytes(src.read(name))
        for name in ('libbbrecomp.so', 'libgow3present.so'):
            (jni/name).write_bytes(src.read('lib/arm64-v8a/'+name))
    (assets/'runtime.sha256').write_text(digest((assets/'runtime.payload').read_bytes())+'\n')
    print('Staged 2010836 native binaries unchanged; updated 3 AOT launch scripts')

def runtime_manifest(data):
    result = {}
    with tarfile.open(fileobj=io.BytesIO(data), mode='r:gz') as archive:
        for member in archive:
            if member.name in result: raise ValueError('Duplicate archive member')
            if member.isfile():
                sha = hashlib.file_digest(archive.extractfile(member), 'sha256').hexdigest()
            else:
                sha = None
            result[member.name] = (member.mode, member.type, member.linkname, sha)
    return result

def other_assets(apk):
    return {n:digest(apk.read(n)) for n in apk.namelist()
            if (n.startswith('lib/') or n.startswith('assets/'))
            and not n.endswith('/') and not n.startswith('assets/dexopt/')
            and n not in ('assets/runtime.payload','assets/runtime.sha256')}

def verify(base, new):
    check_base(base)
    with zipfile.ZipFile(base) as a, zipfile.ZipFile(new) as b:
        before, after = runtime_manifest(payload(a)), runtime_manifest(payload(b))
        if before.keys() != after.keys(): raise ValueError('Runtime members changed')
        for name in before:
            expected = before[name]
            if name in REPLACE:
                expected = (*expected[:3],digest((ROOT/REPLACE[name]).read_bytes()))
            if after[name] != expected: raise ValueError('Unexpected runtime change: '+name)
        if other_assets(a) != other_assets(b): raise ValueError('Unexpected native/asset change')
    print(f'Validated {len(before)} runtime members and all native libraries; only the specified scripts changed')

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode',choices=('eligible','stage','verify'))
    parser.add_argument('paths',nargs='+')
    a=parser.parse_args()
    if a.mode=='eligible': print('true' if eligible(a.paths[0],a.paths[1:]) else 'false')
    elif a.mode=='stage': stage(Path(a.paths[0]))
    else: verify(Path(a.paths[0]),Path(a.paths[1]))
if __name__=='__main__': main()
