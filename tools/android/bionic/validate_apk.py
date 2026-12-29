#!/usr/bin/env python3
"""Validate the separate, game-free Bionic APK rather than the glibc release layout."""
import argparse
import hashlib
import io
import json
from pathlib import Path
import subprocess
import tarfile
import zipfile


def validate_payload(payload, expected_hash):
    if hashlib.sha256(payload).hexdigest() != expected_hash.strip():
        raise ValueError('Runtime payload hash mismatch')
    with tarfile.open(fileobj=io.BytesIO(payload), mode='r:gz') as archive:
        members = {m.name: m for m in archive.getmembers()}
        for name, member in members.items():
            if name.startswith('/') or '..' in Path(name).parts or member.issym() or member.islnk():
                raise ValueError(f'Unsafe runtime member: {name}')
            if name.startswith('rootfs/') or Path(name).name.lower() in {
                    'eboot.bin','eboot.elf','boot-linked.bin','content.bin','patches.bin','lossless.dll'}:
                raise ValueError(f'Unexpected game/glibc content: {name}')
            if any('lsfg' in part.lower() for part in Path(name).parts):
                raise ValueError(f'Removed frame-generation component in runtime: {name}')
            if name.endswith('.pkg'):
                raise ValueError('Player PKG must never be packaged')
        required = ['runtime-manifest.json','gow3port/run-bionic.sh',
                    'gow3port/arm64/bin/gow3-probe','gow3port/arm64/bin/gow3-prepare',
                    'gow3port/arm64/bin/orbis-pkg-util','gow3port/arm64/bin/kgsl-chip-id',
                    'gow3port/arm64/parallel/libgow3gpu.so',
                    'gow3port/arm64/lib/libgow3cpu.so','gow3port/arm64/lib/libgow3gpu.so',
                    'gow3port/arm64/lib/libgow3present.so','gow3port/arm64/lib/libc++_shared.so',
                    'gow3port/arm64/python/bin/python3.13',
                    'gow3port/arm64/python/lib/libpython3.13.so',
                    'gow3port/scripts/gow2018.py','gow3port/scripts/gow_r73.py','gow3port/scripts/game_update.py',
                    'gow3port/scripts/launch_env.py','gow3port/gow3.default.ini']
        for name in required:
            if name not in members or not members[name].isfile():
                raise ValueError(f'Missing Bionic runtime file: {name}')
        for name in required:
            if '/bin/' in name or name.endswith('/run-bionic.sh'):
                if not members[name].mode & 0o111:
                    raise ValueError(f'Runtime executable bit missing: {name}')
        identity = json.load(archive.extractfile('runtime-manifest.json'))
        if (identity.get('schema'),identity.get('runtime_backend'),identity.get('application_id')) != (
                1,'bionic','com.daedalus.gow2018.mali'):
            raise ValueError('Wrong Bionic runtime identity')
        spec = json.loads((Path(__file__).with_name("driver.json")).read_text())
        if identity["driver"]["library_sha256"] != spec["library_sha256"] or "adreno7xx_driver" in identity:
            raise ValueError("Unexpected driver manifest")
        target = "gow3port/arm64/drivers/gen8/" + spec["library"]
        if [n for n in members if "/drivers/" in n and n.endswith(".so")] != [target]:
            raise ValueError("Expected one bundled ICD")
        if hashlib.sha256(archive.extractfile(target).read()).hexdigest() != spec["library_sha256"]:
            raise ValueError("Wrong Turnip build")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('apk',type=Path)
    p.add_argument('--aapt',required=True)
    a=p.parse_args()
    badging=subprocess.check_output([a.aapt,'dump','badging',str(a.apk)],text=True)
    for expected in ["name='com.daedalus.gow2018.mali'","sdkVersion:'30'","targetSdkVersion:'28'",
                     "native-code: 'arm64-v8a'","versionName='0.1.0'"]:
        if expected not in badging:raise ValueError('APK identity mismatch: '+expected)
    with zipfile.ZipFile(a.apk) as apk:
        apk.getinfo('lib/arm64-v8a/libgow3present.so')
        validate_payload(apk.read('assets/runtime.payload'),apk.read('assets/runtime.sha256').decode())
    print('Validated separate ARM64 Bionic APK: identity, payload hash, driver pin and game-free contents')

if __name__=='__main__':main()
