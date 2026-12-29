"""Reuse only the pinned native payload when the ARM64 sources are unchanged."""
import hashlib, io, json, sys, tarfile, zipfile
from pathlib import Path

apk=Path(sys.argv[1])
sha=lambda b: hashlib.sha256(b).hexdigest()
if sha(apk.read_bytes())!='7a6fa3296785c778ea80662a4ebdae7ee60973916cecf60c60e0d2b00dfe334d':
    raise ValueError("Unexpected baseline APK")
if sys.argv[2:] == ['--check']:
    sys.exit(0)
gpu = Path('out/bionic/parallel/libgow3gpu.so')
binary = gpu.read_bytes()
if binary[:6] != b'\x7fELF\x02\x01' or binary[18:20] != b'\xb7\x00' or b'GOW94 visibility' not in binary:
    raise ValueError('Expected R95 AArch64 renderer')
assets=Path("out/android-release/assets")
jni=Path("out/bionic/apk-jni/arm64-v8a")
for p in (assets,jni):
    p.mkdir(parents=True,exist_ok=True)
with zipfile.ZipFile(apk) as z:
    native=z.read('assets/runtime.payload')
    if sha(native)!=z.read('assets/runtime.sha256').decode().strip():
        raise ValueError("Corrupt runtime")
    (jni/'libgow3present.so').write_bytes(z.read('lib/arm64-v8a/libgow3present.so'))
files={'gow3port/arm64/parallel/libgow3gpu.so':gpu,
       'gow3port/run-bionic.sh':'tools/android/bionic/run-bionic.sh',
       'gow3port/scripts/gow2018.py':'scripts/gow2018.py',
       'gow3port/gow3.ini':'tools/android/config/gow3-default.ini',
       'gow3port/gow3.default.ini':'tools/android/config/gow3-default.ini'}
output=assets/'runtime.payload'
with tarfile.open(fileobj=io.BytesIO(native),mode='r:gz') as src,tarfile.open(output,'w:gz',compresslevel=5) as dst:
    dst.add('out/bionic/bin/gow-wad137',arcname='gow3port/arm64/bin/gow-wad137')
    dst.add('scripts/gow_r73.py',arcname='gow3port/scripts/gow_r73.py')
    for entry in src:
        if (entry.name + '/').startswith('gow3port/arm64/drivers/adreno7xx/'):
            continue
        data=src.extractfile(entry) if entry.isfile() else None
        if entry.name in files or entry.name=='runtime-manifest.json':
            if entry.name in files:
                raw=Path(files.pop(entry.name)).read_bytes()
            else:
                info=json.load(data)
                info.pop('adreno7xx_driver',None)
                info['driver']=json.loads(Path('tools/android/bionic/driver.json').read_text())
                info.update(version='0.1.0',runtime_name='daedalus-gow2018-bionic-0.1.0')
                raw=(json.dumps(info,indent=2)+'\n').encode()
            entry.size=len(raw)
            data=io.BytesIO(raw)
        dst.addfile(entry,data)
if files: raise ValueError(files)
(assets/'runtime.sha256').write_text(sha(output.read_bytes())+'\n')
