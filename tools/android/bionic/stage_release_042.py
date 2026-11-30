#!/usr/bin/env python3
"""Repackage only the two runners and independent CPU check from the exact 041 APK.
The 041 native renderers, native CPU/compiler, drivers and presenters remain byte-identical.
"""
import argparse
import hashlib
import io
from pathlib import Path
import re
import subprocess
import tarfile
import zipfile
from validate_apk import validate_payload

ROOT = Path(__file__).resolve().parents[3]
BASE_SHA = "a67a73376289db611322a5eed6126ac41c50f76155124125a66a0b517fb85797"
HOST = "gow3port/arm64/bin/gow3-aot-host-check"
RUN = "gow3port/run-bionic.sh"
VARIANTS = (
    ("runtime", "e03923f38334319aae0d2e85cc8bf0113d471103d0d2098098e48d30e95985e3",
     "com.gow3.android.bionic", ROOT/"tools/android/bionic/run-bionic.sh"),
    ("runtime.mali", "b43042683502abdc45911813de81ebd0c4610aca58a1e7480e7a6b68a69a60e6",
     "com.gow3.android.bionic.malitest", ROOT/"tools/android/bionic/release_mali/run-bionic.sh"),
)
JNI = ("libbbrecomp.so", "libgow3present.so", "libgow3present_mali.so")

def digest(data):
    return hashlib.sha256(data).hexdigest()

def pin(path):
    with path.open("rb") as f:
        assert hashlib.file_digest(f, "sha256").hexdigest() == BASE_SHA, "Wrong exact 041 APK"

def archive(data):
    return tarfile.open(fileobj=io.BytesIO(data), mode="r:gz")

def members(data):
    result = {}
    with archive(data) as t:
        for m in t.getmembers():
            assert m.name not in result, m.name
            result[m.name] = (m.mode, m.type, m.linkname,
                              digest(t.extractfile(m).read()) if m.isfile() else None)
    return result

def audit_host(path):
    data = path.read_bytes()
    assert data[:6] == b"\x7fELF\x02\x01" and int.from_bytes(data[18:20], "little") == 183
    assert int.from_bytes(data[16:18], "little") == 3, "Host check must be a PIE"
    dynamic = subprocess.check_output(["readelf", "-dW", str(path)], text=True)
    needed = set(re.findall(r"NEEDED.*?\[(.*?)\]", dynamic))
    assert "libc.so" in needed and needed <= {"libc.so", "libdl.so", "libm.so"}, needed
    assert "/system/bin/linker64" in subprocess.check_output(["readelf", "-lW", str(path)], text=True)
    print("CPU_CHECK_ELF_OK:", sorted(needed))
    return data

def original(z, variant):
    label, expected, appid, _ = variant
    old = z.read("assets/"+label+".payload")
    assert digest(old) == expected == z.read("assets/"+label+".sha256").decode().strip()
    validate_payload(old, expected, native_only=True, application_id=appid)
    return old

def check(original_data, upgraded, runner, host, appid):
    before, after = members(original_data), members(upgraded)
    assert HOST not in before
    assert set(after) == set(before) | {HOST}, "Unexpected runtime membership change"
    for n, value in before.items():
        expected = (*value[:3], digest(runner)) if n == RUN else value
        assert after[n] == expected, "Unexpected native/static member changed: "+n
    assert after[HOST] == (0o755, tarfile.REGTYPE, "", digest(host))
    validate_payload(upgraded, digest(upgraded), native_only=True, application_id=appid)

def rebuild(old, runner, host, appid):
    out = io.BytesIO()
    seen = False
    with archive(old) as src, tarfile.open(fileobj=out, mode="w:gz", compresslevel=4) as dst:
        for m in src:
            if m.name == RUN:
                assert m.isfile() and not seen
                seen = True
                m.size = len(runner)
                dst.addfile(m, io.BytesIO(runner))
            else:
                assert m.name != HOST
                dst.addfile(m, src.extractfile(m) if m.isfile() else None)
        assert seen
        info = tarfile.TarInfo(HOST)
        info.mode = 0o755
        info.size = len(host)
        dst.addfile(info, io.BytesIO(host))
    result = out.getvalue()
    check(old, result, runner, host, appid)
    return result

def stage(base, helper):
    pin(base)
    host = audit_host(helper)
    assets = ROOT/"out/android-release/assets"
    jni = ROOT/"out/bionic/apk-jni/arm64-v8a"
    assets.mkdir(parents=True, exist_ok=True)
    jni.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(base) as z:
        for n in z.namelist():
            if n.endswith("/"):
                continue
            if n.startswith(("assets/drivers/", "assets/release-notices/", "assets/runtime")):
                relative = Path(n).relative_to("assets")
                assert ".." not in relative.parts and not relative.is_absolute()
                dest = assets/relative
                dest.parent.mkdir(parents=True, exist_ok=True)
                dest.write_bytes(z.read(n))
        for variant in VARIANTS:
            label, _, appid, path = variant
            upgraded = rebuild(original(z, variant), path.read_bytes(), host, appid)
            (assets/(label+".payload")).write_bytes(upgraded)
            (assets/(label+".sha256")).write_text(digest(upgraded)+"\n")
        for n in JNI:
            (jni/n).write_bytes(z.read("lib/arm64-v8a/"+n))
    print("2010842 staged from 041 with only runner/CPU-check changes")

def verify(base, helper, apk):
    pin(base)
    host = audit_host(helper)
    exceptions = {"assets/"+label+s for label, _, _, _ in VARIANTS for s in (".payload", ".sha256")}
    def relevant(z):
        return {n for n in z.namelist() if not n.endswith("/") and
                n.startswith(("assets/", "lib/")) and not n.startswith("assets/dexopt/")}
    with zipfile.ZipFile(base) as old, zipfile.ZipFile(apk) as new:
        assert relevant(old) == relevant(new)
        assert len(new.namelist()) == len(set(new.namelist()))
        for n in relevant(old)-exceptions:
            assert digest(old.read(n)) == digest(new.read(n)), "Native or static asset changed: "+n
        for variant in VARIANTS:
            label, _, appid, path = variant
            upgraded = new.read("assets/"+label+".payload")
            assert digest(upgraded) == new.read("assets/"+label+".sha256").decode().strip()
            check(original(old, variant), upgraded, path.read_bytes(), host, appid)
    print("RELEASE_VERIFIED: exact 041 native CPU/GPU/compiler/presenters/drivers; isolated ISA check, corrected runners, no FEX")

if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("mode", choices=("stage", "verify"))
    p.add_argument("base", type=Path)
    p.add_argument("helper", type=Path)
    p.add_argument("apk", type=Path, nargs="?")
    a = p.parse_args()
    if a.mode == "stage":
        stage(a.base, a.helper)
    else:
        if a.apk is None:
            p.error("verify requires APK")
        verify(a.base, a.helper, a.apk)
