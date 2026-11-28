#!/usr/bin/env python3
"""Use the exact R2 archive packaged in TLOU. Do not change the Gen8 driver."""
import hashlib, io, json, pathlib, sys, tarfile, tempfile, urllib.request, zipfile
from stage_driver import stage
ROOT = pathlib.Path(__file__).resolve().parents[3]
ASSETS = ROOT / 'out/android-release/assets'
DONOR = '7a06c68cc005c3855f176458dce88d216ab63dd47f5f0be147e7452578fe15e6'
R2 = '8d30be022582d0c03b1918c019540491d00439e14e9e5e1359fe0bb19004f781'
URL = 'https://github.com/StevenMXZ/Adreno-Tools-Drivers/releases/download/v39/Turnip_v27.0.0-R2.zip'
PREFIX = 'gow3port/arm64/drivers/adreno7xx/'
def sha(data): return hashlib.sha256(data).hexdigest()
def main():
    donor = pathlib.Path(sys.argv[1])
    if sha(donor.read_bytes()) != DONOR: raise ValueError('TLOU donor mismatch')
    with zipfile.ZipFile(donor) as src:
        name = 'assets/drivers/turnip-v27-r2-a6xx-a7xx.zip'
        if name in src.namelist():
            data = src.read(name)
        else:
            with urllib.request.urlopen(URL, timeout=120) as response:
                data = response.read()
    if sha(data) != R2: raise ValueError('TLOU R2 archive SHA-256 mismatch')
    with zipfile.ZipFile(io.BytesIO(data)) as z:
        meta = json.loads(z.read('meta.json'))
        lib = z.read('libvulkan_freedreno.so')
    spec = dict(id='turnip-v27-r2', name='Turnip v27.0.0-R2', author='StevenMXZ',
        family='adreno-6xx-7xx', archive='Turnip_v27.0.0-R2.zip', url=URL,
        archive_sha256=R2, library='libvulkan_freedreno.so', library_sha256=sha(lib),
        entry='HMI', min_api=meta['minApi'], default_chip_id_prefix='0x43',
        source='https://github.com/StevenMXZ/Adreno-Tools-Drivers/releases/tag/v39')
    with tempfile.TemporaryDirectory() as work:
        work = pathlib.Path(work)
        (work/'driver.zip').write_bytes(data)
        stage(work/'driver.zip', work/'r2', spec)
        replacements = {PREFIX+p.name:p.read_bytes() for p in (work/'r2').iterdir()}
    payload = ASSETS/'runtime.payload'
    if sha(payload.read_bytes()) != (ASSETS/'runtime.sha256').read_text().strip():
        raise ValueError('Input payload hash mismatch')
    new = payload.with_suffix('.r2')
    with tarfile.open(payload,'r:gz') as old, tarfile.open(new,'w:gz',compresslevel=4) as out:
        for member in old:
            if member.name == 'runtime-manifest.json':
                manifest = json.load(old.extractfile(member))
                manifest['adreno7xx_driver'] = spec
                data = (json.dumps(manifest,indent=2)+'\n').encode()
            elif member.name in replacements:
                data = replacements.pop(member.name)
            else:
                out.addfile(member,old.extractfile(member) if member.isfile() else None)
                continue
            member.size = len(data)
            out.addfile(member,io.BytesIO(data))
        for name,data in replacements.items():
            member=tarfile.TarInfo(name); member.mode=0o755 if name.endswith('.so') else 0o644
            member.size=len(data); out.addfile(member,io.BytesIO(data))
    new.replace(payload)
    (ASSETS/'runtime.sha256').write_text(sha(payload.read_bytes())+'\n')
    print('UB2 R2 verified archive:',R2,'library:',spec['library_sha256'])
if __name__ == '__main__': main()
