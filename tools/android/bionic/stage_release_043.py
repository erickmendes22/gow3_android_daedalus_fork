#!/usr/bin/env python3
"""Upgrade three native Mali components from the exact 2010842 APK.
Preserve every Snapdragon byte, both independent CPU checks, AOT, drivers and JNI.
"""
import argparse
import hashlib
import io
from pathlib import Path
import subprocess
import tarfile
import tempfile
import zipfile
from validate_apk import validate_payload

ROOT = Path(__file__).resolve().parents[3]
BASE_SHA = "b985326459311d397e3c021c831297437997c1335b12d2cd96fce9c65ec7896d"
SNAP_SHA = "3f1f49628f0f9f8bc96370801508010626f1f35bb33e037d31ab959d910c82b4"
MALI_SHA = "f45f985743f171b4a04d6ba810df04256fc83f6d7eda73e680d126d42adc6a3d"
PAYLOAD = "assets/runtime.mali.payload"
HASH = "assets/runtime.mali.sha256"
GPU = "gow3port/arm64/lib/libgow3gpu.so"
PROBE = "gow3port/arm64/bin/gow3-probe"
CPU = "gow3port/arm64/lib/libgow3cpu.so"
ALIAS = "gow3port/arm64/lib/libbbcpu.so"
LIBCXX = "gow3port/arm64/lib/libc++_shared.so"
BLOODFRAME = "gow3port/arm64/lib/libbloodframe.so"
CHANGE = {GPU: "lib/libgow3gpu.so", PROBE: "bin/gow3-probe", BLOODFRAME: "lib/libbloodframe.so"}
JNI = ("libbbrecomp.so", "libgow3present.so", "libgow3present_mali.so")

def digest(data):
    return hashlib.sha256(data).hexdigest()

def pin(path):
    with path.open("rb") as f:
        assert hashlib.file_digest(f,"sha256").hexdigest() == BASE_SHA, "Wrong exact base APK"

def payload(z):
    s, m = z.read("assets/runtime.payload"), z.read(PAYLOAD)
    assert digest(s) == SNAP_SHA == z.read("assets/runtime.sha256").decode().strip()
    assert digest(m) == MALI_SHA == z.read(HASH).decode().strip()
    validate_payload(s, SNAP_SHA, native_only=True)
    validate_payload(m, MALI_SHA, native_only=True, application_id="com.gow3.android.bionic.malitest")
    return m

def archive(data):
    return tarfile.open(fileobj=io.BytesIO(data), mode="r:gz")

def native_files(native):
    result = {name:(native/path).read_bytes() for name,path in CHANGE.items()}
    for name, data in result.items():
        assert data[:6] == b"\x7fELF\x02\x01" and int.from_bytes(data[18:20], "little") == 183, name
    return result

def check_native(old, new):
    with tempfile.TemporaryDirectory() as tmp:
        p = Path(tmp)
        for member, data in new.items():
            previous = old.extractfile(member).read()
            assert digest(data) != digest(previous), "Mali native build is unchanged: "+member
            for label, content in (("before",previous),("after",data)):
                (p/label).write_bytes(content)
            def dynamic(path):
                lines = subprocess.check_output(["readelf","-dW",str(path)],text=True)
                return {l.split("[",1)[1].split("]",1)[0] for l in lines.splitlines() if "(NEEDED)" in l}
            assert dynamic(p/"after") == dynamic(p/"before"), "Native ABI dependency changed: "+member
            def exports(path):
                out = subprocess.check_output(["readelf","--dyn-syms","-W",str(path)],text=True)
                result = set()
                for line in out.splitlines():
                    fields = line.split()
                    if len(fields) >= 8 and fields[0].endswith(":") and fields[4] in ("GLOBAL","WEAK") and fields[6] != "UND":
                        name=fields[7].split("@")[0]
                        if name.startswith(("runtime_","gow3gpu_","bb_lsfg_")):
                            result.add(name)
                return result
            assert exports(p/"before") <= exports(p/"after"), "Required public native API removed: "+member
            if member == PROBE:
                assert "runtime_memory_store_backing_vector" in exports(p/"after")
                assert "runtime_memory_store_backing_exact" in exports(p/"after")
                assert b"GOW3_FATAL_NATIVE sig=" in data
            if member == GPU:
                assert b"GOW3_MALI_BLOODFRAME_INPUTS_SEEDED" in data
                assert b"GOW3_MALI_BLOODFRAME_GROUPED_OUTPUT" in data
            if member == BLOODFRAME:
                assert b"GOW3_PANVK_TRANSFER_ONLY" in data
                assert {"bb_lsfg_init","bb_lsfg_present","bb_lsfg_wait"} <= exports(p/"after")

def extract_cpu(base, destination):
    pin(base)
    destination.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(base) as z, archive(payload(z)) as t:
        for member in (CPU,ALIAS,LIBCXX):
            (destination/Path(member).name).write_bytes(t.extractfile(member).read())
    print("Using original native ARM64 CPU and C++ runtime for the new probe")

def rebuild(original, changes):
    out = io.BytesIO()
    seen = set()
    with archive(original) as old, tarfile.open(fileobj=out,mode="w:gz",compresslevel=4) as new:
        check_native(old,changes)
        for member in old.getmembers():
            if member.name in changes:
                assert member.isfile() and member.name not in seen
                data=changes[member.name]
                member.size=len(data)
                new.addfile(member,io.BytesIO(data))
                seen.add(member.name)
            else:
                new.addfile(member,old.extractfile(member) if member.isfile() else None)
    assert seen == set(changes)
    return out.getvalue()

def members(data):
    result = {}
    with archive(data) as t:
        for m in t.getmembers():
            assert m.name not in result
            result[m.name] = (m.mode,m.type,m.linkname,digest(t.extractfile(m).read()) if m.isfile() else None)
    return result

def check_mali(original, upgraded, changes):
    before, after = members(original), members(upgraded)
    assert set(before) == set(after), "Mali payload member list changed"
    for name, meta in before.items():
        expected = (*meta[:3],digest(changes[name])) if name in changes else meta
        assert after[name] == expected, "Unexpected runtime component changed: "+name
    validate_payload(upgraded,digest(upgraded),native_only=True,application_id="com.gow3.android.bionic.malitest")

def stage(base,native):
    pin(base)
    changes=native_files(native)
    assets=ROOT/"out/android-release/assets"
    jni=ROOT/"out/bionic/apk-jni/arm64-v8a"
    assets.mkdir(parents=True,exist_ok=True)
    jni.mkdir(parents=True,exist_ok=True)
    with zipfile.ZipFile(base) as z:
        original=payload(z)
        upgraded=rebuild(original,changes)
        check_mali(original,upgraded,changes)
        # Static app assets and AndroidX/bridge libraries come from the unchanged Gradle sources.
        for name in z.namelist():
            if name.endswith("/"):
                continue
            if name.startswith(("assets/drivers/","assets/release-notices/","assets/runtime")):
                relative=Path(name).relative_to("assets")
                assert ".." not in relative.parts and not relative.is_absolute()
                dest=assets/relative
                dest.parent.mkdir(parents=True,exist_ok=True)
                dest.write_bytes(z.read(name))
        (assets/"runtime.mali.payload").write_bytes(upgraded)
        (assets/"runtime.mali.sha256").write_text(digest(upgraded)+"\n")
        for name in JNI:
            (jni/name).write_bytes(z.read("lib/arm64-v8a/"+name))
    print("Staged only the three rebuilt Mali binaries from exact 042")

def verify(base,native,apk):
    pin(base)
    changes=native_files(native)
    with zipfile.ZipFile(base) as old, zipfile.ZipFile(apk) as new:
        original=payload(old)
        relevant=lambda z: {n for n in z.namelist() if not n.endswith("/") and n.startswith(("assets/","lib/")) and not n.startswith("assets/dexopt/")}
        assert relevant(old)==relevant(new), "APK asset or library membership changed"
        assert len(new.namelist()) == len(set(new.namelist())), "Duplicate APK entry"
        for n in relevant(old)-{PAYLOAD,HASH}:
            assert digest(old.read(n)) == digest(new.read(n)), "Non-Mali asset or native binary changed: "+n
        upgraded=new.read(PAYLOAD)
        assert digest(upgraded)==new.read(HASH).decode().strip()
        check_mali(original,upgraded,changes)
    print("RELEASE_VERIFIED: exact 2010842 Snapdragon, host check, drivers, CPU, compiler, JNI and static assets; only Mali renderer/probe/Bloodframe differ")

if __name__=="__main__":
    p=argparse.ArgumentParser()
    p.add_argument("mode",choices=("extract-cpu","stage","verify"))
    p.add_argument("base",type=Path)
    p.add_argument("native",type=Path)
    p.add_argument("apk",type=Path,nargs="?")
    a=p.parse_args()
    if a.mode=="extract-cpu": extract_cpu(a.base,a.native)
    elif a.mode=="stage": stage(a.base,a.native)
    else:
        if a.apk is None: p.error("verify requires release APK")
        verify(a.base,a.native,a.apk)
