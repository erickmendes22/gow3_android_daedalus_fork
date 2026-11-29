#!/usr/bin/env python3
"""Stage only the SHA-pinned 2010824 runtime for the 2010825 launcher UI fix."""
import argparse
import hashlib
import zipfile
from pathlib import Path

BASE = '15b026e8859b2bfb81fabdcb6a08ee16ac5ac468'
APK_SHA = '5fab9daf576fa0efe1571b69991e8002637b8eeb9c6a11f7acd975fab125946b'
ROOT = Path(__file__).resolve().parents[3]

def digest(data):
    return hashlib.sha256(data).hexdigest()

def assert_ui_only(parent, changed):
    # Do not accidentally reuse the renderer for a future source change.
    allowed = {
        'android-launcher/app/src/main/java/com/gow3/android/feature/home/HomeScreen.kt',
        'android-launcher/app/src/main/java/com/gow3/android/feature/mods/ModsScreen.kt',
        'android-launcher/app/src/main/java/com/gow3/android/ui/components/Ub2PerformanceOptions.kt',
        'android-launcher/app/src/main/res/values/strings.xml',
        'android-launcher/app/src/main/res/values-pt-rBR/strings.xml',
        'android-launcher/app/src/main/res/values-zh-rCN/strings.xml',
        'android-launcher/app/build.gradle.kts',
        '.github/workflows/gow3-ub2-aot-launcher-fix.yml',
        'tools/android/bionic/reuse_ub2_ui_runtime.py',
        'tests/test_ub2_performance_ui.py',
    }
    return parent == BASE and bool(changed) and set(changed) <= allowed

def runtime_entries(apk):
    return {name: digest(apk.read(name)) for name in apk.namelist()
            if (name.startswith('assets/') and not name.startswith('assets/dexopt/')
                or name.startswith('lib/arm64-v8a/')) and not name.endswith('/')}

def stage(previous):
    if digest(previous.read_bytes()) != APK_SHA:
        raise ValueError('2010824 baseline APK SHA-256 mismatch')
    if (previous.parent/'source-commit.txt').read_text().strip() != BASE:
        raise ValueError('2010824 source commit mismatch')
    with zipfile.ZipFile(previous) as apk:
        for name in apk.namelist():
            if name in ('assets/runtime.payload','assets/runtime.sha256') or (
                    name.startswith('assets/drivers/') and not name.endswith('/')):
                relative = Path(name)
                if '..' in relative.parts:
                    raise ValueError('Unsafe baseline entry')
                target = ROOT/'out/android-release'/relative
            elif name in ('lib/arm64-v8a/libbbrecomp.so','lib/arm64-v8a/libgow3present.so'):
                target = ROOT/'out/bionic/apk-jni'/Path(name).relative_to('lib')
            else:
                continue
            target.parent.mkdir(parents=True,exist_ok=True)
            target.write_bytes(apk.read(name))
    print('Staged exact 2010824 runtime and native JNI files')

def verify(previous, current):
    if digest(previous.read_bytes()) != APK_SHA:
        raise ValueError('Baseline APK hash mismatch')
    with zipfile.ZipFile(previous) as old, zipfile.ZipFile(current) as new:
        a,b=runtime_entries(old),runtime_entries(new)
        if a!=b:
            changed=sorted(name for name in a.keys()|b.keys() if a.get(name)!=b.get(name))
            raise ValueError('Native/runtime content changed: '+str(changed))
        classes=[new.read(x) for x in new.namelist() if x.startswith('classes') and x.endswith('.dex')]
        for token in (b'Ub2PerformanceOptionsKt',b'patch_msaa_1x',b'ub2_effect_vrs',b'ub2_texture_lod'):
            if not any(token in c for c in classes):
                raise ValueError('Missing compiled UI contract: '+repr(token))
    print(f'Verified all {len(a)} runtime asset/native file hashes and compiled UI symbols')

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('mode',choices=['stage','verify','eligible'])
    parser.add_argument('paths',nargs='+')
    args=parser.parse_args()
    if args.mode=='eligible':
        print('true' if assert_ui_only(args.paths[0],args.paths[1:]) else 'false')
    elif args.mode=='stage':
        stage(Path(args.paths[0]))
    else:
        verify(Path(args.paths[0]),Path(args.paths[1]))

if __name__=='__main__':
    main()
