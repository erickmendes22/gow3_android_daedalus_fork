"""Reuse only the pinned native payload when the ARM64 sources are unchanged."""
import hashlib, io, json, sys, tarfile, zipfile
from pathlib import Path

apk=Path(sys.argv[1])
sha=lambda b: hashlib.sha256(b).hexdigest()
if sha(apk.read_bytes())!='fc6045e895736ab11a5755d0f9ae703eb70f036fdc4e55d0c067085a3e1fa355':
    raise ValueError("Unexpected baseline APK")
assets=Path("out/android-release/assets")
jni=Path("out/bionic/apk-jni/arm64-v8a")
for p in (assets,jni):
    p.mkdir(parents=True,exist_ok=True)
with zipfile.ZipFile(apk) as z:
    native=z.read('assets/runtime.payload')
    if sha(native)!=z.read('assets/runtime.sha256').decode().strip():
        raise ValueError("Corrupt runtime")
    (jni/'libgow3present.so').write_bytes(z.read('lib/arm64-v8a/libgow3present.so'))
files={'gow3port/run-bionic.sh':'tools/android/bionic/run-bionic.sh',
       'gow3port/scripts/gow2018.py':'scripts/gow2018.py',
       'gow3port/gow3.ini':'tools/android/config/gow3-default.ini',
       'gow3port/gow3.default.ini':'tools/android/config/gow3-default.ini'}
output=assets/'runtime.payload'
with tarfile.open(fileobj=io.BytesIO(native),mode='r:gz') as src,tarfile.open(output,'w:gz',compresslevel=5) as dst:
    for entry in src:
        data=src.extractfile(entry) if entry.isfile() else None
        if entry.name in files or entry.name=='runtime-manifest.json':
            if entry.name in files:
                raw=Path(files.pop(entry.name)).read_bytes()
            else:
                info=json.load(data)
                info.update(version='0.1.0-r65-bionic',runtime_name='daedalus-gow2018-bionic-0.1.0-r65')
                raw=(json.dumps(info,indent=2)+'\n').encode()
            entry.size=len(raw)
            data=io.BytesIO(raw)
        dst.addfile(entry,data)
if files: raise ValueError(files)
(assets/'runtime.sha256').write_text(sha(output.read_bytes())+'\n')
