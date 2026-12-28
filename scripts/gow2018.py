"""God of War 01.35 US and EU. Patterns by illusion and TL431 (PS-Game-Patch,
GodOfWar-Orbis.xml). Offsets below are guest RVAs checked against the linked image and ELF.
Mapping, resolution, fog and shadows from Bachata S4 v0.2.8, GodOfWar2018.xml.
https://github.com/JICA98/Bachata-S4/releases/tag/v0.2.8
Source SHA-256: 4bd6dfb7a0ee58d8d2f26d63461de99bc0134d6aae20e769b71293c56bd835ee
"""
import hashlib
import os
from pathlib import Path
import struct
import sys

SHA = '6d9f62874da27d9545b3b215dae82177aae5ec1019d659a3a5de0926a7e548ba'
CALL = bytes.fromhex('e86ef2b300')
SITE = 0x130edd
MODES = {'424p': (754, 424), '480p': (854, 480), '720p': (1280, 720), '540p': (960, 540), '360p': (640, 360)}


# Model draw groups. The two dispatch paths enter only after the original
# distance and visibility checks. Native streaming, blend and draw submission
# at 0x2fc790 are retained. Offsets are relative to CUSA07408 01.35.
LOD_SCALES = {"1": (0xcf1128,1.125), "2": (0xcecba8,1.25), "3": (0xcc0770,2.0)}

def model_lod(level):
    # Both sites use rcx=count, rax=table, rsi=3*count, xmm1=surface distance.
    # Search backwards in 12-byte rows. Return negative on no match. Only
    # a row with a nonempty draw range AND a nonempty successor may shift.
    factor,_ = LOD_SCALES[level]
    first = bytes.fromhex("e80a00000085d20f8867010000eb2c89ca488d04b0ffca781e4883e80cc5f82e0872f2ffc939ca740e8b7808663b780a7305e9932a0000c3909090")
    # The bias helper caps the input at the next threshold. It can only
    # advance one nonempty level. Keep the actual outer visibility limits unchanged.
    second = (bytes.fromhex("e84fd5ffff85d20f888c010000eb218b7814663b78167315c5f2590d") +
              struct.pack("<i", factor-0x2fff18) +
              bytes.fromhex("c5f25d480cc5f82e480c83daffc39090"))
    yield 0x2fd43d,bytes.fromhex("4889cf8d51ff488d44b0f448ffc7c5f82e08731f48ffcfffca4883c0f44883ff017febe94c01000066662e0f1f84000000000085d20f8839010000"),first
    yield 0x2ffef8,bytes.fromhex("4889cf8d51ff488d44b0f448ffc7c5f82e08731448ffcfffca4883c0f44883ff017febe97101000085d20f8869010000"),second

EU_TITLES = frozenset(('CUSA07410', 'CUSA07411', 'CUSA07412'))
TITLES = EU_TITLES | {'CUSA07408'}


def read_profile(game, out):
    # Never reuse a previous game's patch list after a rejected launch.
    (out / 'patches.bin').unlink(missing_ok=True)
    if __package__:
        from .prepare import read_sfo
    else:
        from prepare import read_sfo
    sfo = read_sfo(game / 'sce_sys/param.sfo') or {}
    title, version = sfo.get('TITLE_ID'), sfo.get('APP_VER')
    if title not in TITLES:
        raise ValueError('Unsupported or missing TITLE_ID in param.sfo')
    print(f'GOW2018 profile title={title} APP_VER={version!r}', flush=True)
    if version in ('01.35', '1.35'):
        return title, '01.35'
    # A merged update may advertise 01.36. Metadata alone must never
    # authorize writes. Require the full ELF and linked catalog below.
    if title == 'CUSA07410' and version in ('01.36', '1.36'):
        return title, '01.36'
    supported = '01.35 or compatible 01.36' if title == 'CUSA07410' else '01.35'
    raise ValueError(f'{title} {version!r} installed only. Install matching update {supported}')


def check_version(game, out):
    return read_profile(game, out)[0]



def menu_content139(folder):
    """Inspect the effective view only. Missing optional indexes are not fatal."""
    try:
        names = {}
        duplicates = set()
        for entry in folder.iterdir():
            key = entry.name.casefold()
            if key in names:
                duplicates.add(key)
            names[key] = entry
        def present(name):
            entry = names.get(name)
            return bool(entry and entry.is_file() and entry.stat().st_size)
        expected = [f'patch.01.{rev}.{kind}' for kind in ('texpack', 'lodpack')
                    for rev in ('01','02','03','10','11','12')]
        observed = sorted({name.removesuffix('.toc') for name in names
                           if name.startswith('patch.') and
                           name.removesuffix('.toc').endswith(('.lodpack','.texpack'))})
        incomplete = [name for name in observed if not (present(name) and present(name+'.toc'))]
        absent = [name for name in expected if name not in observed]
        print('GOW139 menu content knownLegacyUI=1 '
              f'packPairs={len(observed)-len(incomplete)} '
              f'incomplete={",".join(incomplete[:12]) or "none"} '
              f'absentProbes={",".join(absent) or "none"} '
              f'caseConflicts={len(duplicates)}', flush=True)
    except OSError as error:
        print(f'GOW139 menu content scan unavailable errno={error.errno}', flush=True)


# EU 01.36 with the older UI script. Both Idle and UnIdle pass only the
# boolean. Select channel zero only for the missing slot. Explicit numbers
# and invalid values still go through the original Lua integer checker.
EU138 = 'f6a68362d5d8d4ce4a59dd85b9c54c5df066331855c4ea825d51cbf8b69d05a4'
UI138 = '48efd3d2924ebb671a45132daabd08f547da15ccc1d03500de88bd4cc1778d3c'
BINDING138 = 'd8c868969f328f91806977c26774f98651f26ea28b996864fe1ae328c4150136'

def ui138(game, title, version, digest, boot, start, elf):
    if (title,version,digest)!=('CUSA07410','01.36',EU138):
        return []
    path=Path(game)
    for name in ('exec','wad','orbis_le','r_ui.wad'):
        if (path/name).exists():
            path=path/name
        elif path.is_dir():
            found=next((x for x in path.iterdir() if x.name.lower()==name),None)
            if not found:
                return []
            path=found
        else:
            return []
    if not path.is_file() or path.stat().st_size!=26709248:
        return []
    with path.open('rb') as f:
        if hashlib.file_digest(f,'sha256').hexdigest()!=UI138:
            return []
    menu_content139(path.parent)
    base=0x68c010
    for image,off in ((boot,start),(elf,0x4000)):
        image.seek(off+base)
        raw=image.read(0x190)
        if hashlib.sha256(raw).hexdigest()!=BINDING138:
            raise ValueError('Unexpected EU UI binding, no writes applied')
    # Preserve the method receiver, the boolean path and the bitmask logic.
    # Compact the nonboolean case into SETNE. Use only this method's tail.
    guard=0x68c18a
    def rel(op,at,target):
        return bytes([op])+struct.pack('<i',target-at-5)
    parts=[
        (0x68c119,rel(0xe8,0x68c119,guard)),
        (0x68c170,bytes.fromhex('85 c9 0f 95 c3 eb 9a 90')),
        (0x68c184,bytes.fromhex('31 db 31 c0 eb 94')),
        # Next Lua TValue slot < L->top => tail-call original checkinteger.
        (guard,bytes.fromhex('48 83 c0 10 49 3b 46 10 73 05')+
               rel(0xe9,guard+10,0x997ef0)+bytes.fromhex('31 c0 c3')),
    ]
    print('GOW138 EU UI Idle/UnIdle missing channel=0 explicit=original')
    return [(at,raw[at-base:at-base+len(data)],data) for at,data in parts]

def verify(path, title='CUSA07408', *, with_digest=False):
    sha = hashlib.sha256()
    with path.open('rb') as stream:
        for chunk in iter(lambda: stream.read(1 << 20), b''):
            sha.update(chunk)
    digest = sha.hexdigest()
    if title not in TITLES or (digest != SHA and title not in EU_TITLES):
        raise ValueError(f'Unsupported eboot SHA-256 {digest} for {title}')
    print(f'GOW2018 eboot sha256={digest} reference={int(digest == SHA)}', flush=True)
    return (digest == SHA,digest) if with_digest else digest == SHA

SURFACES = {**MODES, '288p': (512,288), '240p': (427,240), '180p': (320,180)}

def plan(fps, resolution, low, fog="0", shadows="all", reflections="auto", ssr="1", ao="1", dof="1", model="0"):
    if fps not in ('30', '60') or resolution not in (*MODES, 'native') or low not in ('0','1'):
        raise ValueError('Invalid GOW 2018 settings')
    if fog not in ('0','1') or shadows not in ('all','sun','off'):
        raise ValueError('Invalid fog or shadow mode')
    if ssr not in ('0','1') or ao not in ('0','1') or dof not in ('0','1'):
        raise ValueError('Invalid AO, SSR or DOF mode')
    if reflections not in ('auto', '540p', '360p', '288p', '240p', '180p'):
        raise ValueError('Invalid reflection resolution')
    if model != "0" and model not in LOD_SCALES:
        raise ValueError('Invalid model detail')
    # FSR uses the same verified mirror/refraction RVAs. Bound each pair
    # by the internal viewport, including when the user picked a larger mirror.
    # The XML's 0x400000 load base is absent from G3PATCH2 offsets.
    yield 0xcd70d,struct.pack('<Q',0xfaaaa00000),struct.pack('<Q',0x4b80000000)
    if fps == '60':
        yield SITE, CALL, bytes.fromhex('b800000000')
    if resolution in MODES:
        w,h = MODES[resolution]
        def word(n):
            return struct.pack('<I',n)
        def load(x,y):
            return b'\xbe'+word(y)+b'\xba'+word(x)
        yield 0xcec710, struct.pack('<4I',1920,1080,1920,1080),struct.pack('<4I',w,h,w,h)
        yield 0xe664d, load(1920,1080),load(w,h)
        for at in (0xe6604,0xe665d,0xe6671):
            yield at,word(1920),word(w)
        for at in (0xe6667,0xe667b):
            yield at,word(1080),word(h)
        yield 0xe66de,b'\xbf'+word(1920),b'\xbf'+word(w)
        if (resolution == '720p' or os.getenv('GOW2018_FSR') == '1' or
                os.getenv('GOW109_SURFACES') == '1'):
            # CUSA07408 01.35 fixed-size mirror and opaque refraction pairs.
            # Change only width and height, preserving format, flags and names.
            rw,rh = (w,h) if reflections == 'auto' else SURFACES[reflections]
            if rw > w or rh > h:
                rw,rh = w,h
            for at in (0x10097e0, 0x1009800, 0x1009820, 0x1009840):
                yield at, struct.pack('<II',1920,1080), struct.pack('<II',rw,rh)
    if fog == '1':
        for at,original in [(0x34cf43,'e8c8b2feff'),(0x34d08f,'e87cb1feff'),(0x34d1d0,'e83bb0feff')]:
            yield at,bytes.fromhex(original),bytes.fromhex('0f1f440000')
    if shadows == 'sun':
        yield 0x31aac2,bytes.fromhex('0f8f8ef6ffff'),bytes.fromhex('e98ff6ffff90')
    elif shadows == 'off':
        yield 0x31a150,bytes.fromhex('0f854e090000'),bytes.fromhex('660f1f440000')
    # Native SSAO+SSR pass enable flag. When false, setup skips the
    # AO/SSR/blur workers and execution takes the existing white-AO clear
    # at RVA 0x43228b. Keep the normal cleanup/sync path.
    if ao == '0':
        yield 0x315d68, bytes.fromhex('c605d138180201'), bytes.fromhex('c605d138180200')
    # The per-frame SSR intensity in 0x2499654 controls both the producer
    # and consumers: setup tests intensity > 0 at 0x4306ac, execution
    # tests the resulting field at 0x431b0c; lighting uses the same
    # intensity at 0x42db19. Initial value is already zero. Replace only
    # the 3-byte load of the intensity, not surrounding camera settings.
    if ssr == '0' or ao == '0':
        yield 0x34749c, bytes.fromhex('8b4348'), bytes.fromhex('31c090')
    # The SetDOF script API sets the camera's +0xad enable byte.
    # Force only the rendering-side native zero-CoC-enable branch; camera
    # scripting, focus distances and the shared post pass remain unchanged.
    if dof == '0':
        yield 0x345b7d, bytes.fromhex('7506'), bytes.fromhex('6690')
    if model != "0":
        yield from model_lod(model)
    # Minimum only. The native fade weight also enables submission of the
    # following mesh. Narrow only a non-streamed interior blend, preserving
    # the original final fade, streaming checks and both visibility tests.
    # At 0x2fc9bc r15 holds 3*row, xmm3 the weight, xmm2 zero.
    if model == "3":
        yield 0x2fc9bc, bytes.fromhex(
            "488b9db0feffff4584c90f99c04139d50f9ec1c5f82edac5fa111b75060f8bf5feffff08c10f85edfeffff8d4201488b8dc0feffff4898488d04400fb7448608488bb5b8feffff0fb704414c6314864c8d0486430fb7440266a8080f84b7feffff"), bytes.fromhex(
            "488b9db0feffffc5fa111b4139d57e4b4584c97946c5f82eda7a02743e420fb744be14488b8dc0feffff0fb70441488bb5b8feffff4c6314864c8d0486430fb7440266a808751ac5e258dbc5e25c1d11129f00c5e25fdac5fa111be9b8feffff90")
    if low == '1':
        yield 0x3111bc,b'\x01',b'\x00'
        yield 0x420e5d,bytes.fromhex('8b0559810702'),bytes.fromhex('b80000803f90')

def verify_link(boot,start):
    boot.seek(8)
    size,entry,ns,nr,nn,flags,*extra,nt = struct.unpack('<12Q',boot.read(96))
    if nt > 16 or nn > 65536 or nr > 1000000 or ns > 1024:
        raise ValueError('Invalid module table')
    boot.seek(104+56*nt)
    nb, = struct.unpack('<Q',boot.read(8))
    if nb > nn or boot.tell()+nb*24+ns*24+nn*128+nr*32 != start:
        raise ValueError('Invalid linked header size')
    bindings = {i:a for i,a,k in struct.iter_unpack('<3Q',boot.read(nb*24)) if k==1}
    boot.seek(ns*24,1)
    names = [n.rstrip(b'\0') for n, in struct.iter_unpack('128s',boot.read(nn*128))]
    # Both guest libraries must use the same pair of heap functions.
    for nid in (b'tIhsqj0qsFE',b'gQX+4GDQjpM'):
        addresses = {bindings.get(names.index(nid+lib)) for lib in (b'#libc',b'#libSceLibcInternal')}
        if len(addresses)!=1 or None in addresses:
            raise ValueError('Inconsistent guest allocator bindings')
    relocs = boot.read(nr*32)
    boot.seek(start+SITE)
    call = boot.read(5)
    if call != CALL:
        raise ValueError('Unexpected flip-rate call')
    plt = SITE+5+struct.unpack('<i',call[1:])[0]
    boot.seek(start+plt)
    op,delta = struct.unpack('<2si',boot.read(6))
    slot = plt+6+delta
    targets = [i for at,k,i,a in struct.iter_unpack('<4Q',relocs) if at==slot and k==1]
    if op != b'\xff\x25' or len(targets)!=1 or names[targets[0]] != b'CBiu4mCE1DA#libSceVideoOut':
        raise ValueError('Expected sceVideoOutSetFlipRate')

def reflections_off92():
    # CUSA07408 01.35. Keep the native mirror-active byte at its reset
    # value. Model selection, mirror stencil/geometry/env-map scheduling
    # and the per-view constants all consult 0x253ac6c.
    yield 0xfb0af, bytes.fromhex('c605b6fb430201'), bytes.fromhex('c605b6fb430200')
    # Keep ReflectionPass (0x48) and WaitForReflectionPass (0x49).
    # Their shared lighting work is required even with SSR and mirrors off.

def patch_catalog():
    """Derive the complete 1.35 signature set from the actual patch generators."""
    base = ('60', '720p', '1', '1')
    sites = {}
    for mode in ('sun', 'off'):
        for at, original, _ in plan(*base, mode, 'auto', '0', '0', '0', '3'):
            if sites.setdefault(at, original) != original:
                raise ValueError(f'Conflicting original bytes at {at:#x}')
    for at, original, _ in reflections_off92():
        sites[at] = original
    for at, scale in LOD_SCALES.values():
        sites[at] = struct.pack('<f', scale)
    return sites


def patch_name(at):
    if at in (address for address, _ in LOD_SCALES.values()):
        return 'model-scale'
    if at in (0x2fd43d, 0x2ffef8, 0x2fc9bc):
        return 'model-lod'
    if at in (0x34cf43, 0x34d08f, 0x34d1d0):
        return 'fog'
    if at in (0x10097e0, 0x1009800, 0x1009820, 0x1009840):
        return 'refraction'
    return {
        0xcd70d: 'memory-map', SITE: 'fps', 0x31aac2: 'sun-shadows',
        0x31a150: 'shadows-off', 0x315d68: 'ao', 0x34749c: 'ssr',
        0x345b7d: 'dof', 0x3111bc: 'taa', 0x420e5d: 'sharpness',
        0xfb0af: 'mirrors',
    }.get(at, 'resolution')


def diagnose(boot, start, elf, writes, model, reference):
    active = {at: old for at, old, _ in writes}
    if model != '0':
        at, scale = LOD_SCALES[model]
        active[at] = struct.pack('<f', scale)
    sites = patch_catalog()
    if any(sites.get(at) != original for at, original in active.items()):
        raise ValueError('Patch signature absent from 1.35 catalog')
    failed = []
    for at, original in sites.items():
        mismatch = []
        for image, offset, name in ((boot, start, 'linked'), (elf, 0x4000, 'elf')):
            image.seek(offset + at)
            if image.read(len(original)) != original:
                mismatch.append(name)
        if mismatch:
            print(f'GOW2018 patch mismatch name={patch_name(at)} RVA={at:#x} image={",".join(mismatch)} '
                  f'selected={int(at in active)}')
            if not reference or at in active:
                failed.append(at)
    print(f'GOW2018 patch audit sites={len(sites)} selected={len(active)} '
          f'blocking={len(failed)}', flush=True)
    if failed:
        raise ValueError('Incompatible 1.35 patch locations. No patches applied')


def build(game,out,fps,resolution,low,fog="0",shadows="all",reflections="auto", ssr="1", ao="1", dof="1", model="0"):
    target = out/'patches.bin'
    title, version = read_profile(game, out)
    reference,digest = verify(game/'eboot.bin', title, with_digest=True)
    no_reflections = os.getenv('GOW92_NO_MIRRORS') == '1'
    if no_reflections:
        ssr = '0'
    writes = list(plan(fps,resolution,low,fog,shadows,reflections,ssr,ao,dof,model))
    if no_reflections:
        writes.extend(reflections_off92())
    with (out/'boot-linked.bin').open('rb') as boot, (out/'eboot.elf').open('rb') as elf:
        magic,size,entry = struct.unpack('<8sQQ',boot.read(24))
        start = boot.seek(0,2)-size
        if magic != b'G3PROBE5' or entry != 0x19c0 or start <= 0:
            raise ValueError('Wrong linked image')
        diagnose(boot, start, elf, writes, model, reference and version == "01.35")
        verify_link(boot,start)
        writes.extend(ui138(game,title,version,digest,boot,start,elf))
        data = bytearray(struct.pack('<8sQQ',b'G3PATCH2',0,len(writes)))
        for at,old,new in writes:
            data.extend(struct.pack('<QQ',at,len(new))+new)
    surfaces = {at: struct.unpack('<II', new) for at, _, new in writes
                if at in (0x10097e0, 0x1009800, 0x1009820, 0x1009840)}
    rw, rh = surfaces.get(0x1009800, (1920,1080))
    print(f'GOW109 refraction={rw}x{rh} patched={len(surfaces)}')
    applied = f'{rh}p' if surfaces else 'auto'
    print(f'GOW62 eboot reflections_requested={reflections} applied={applied} main={resolution} AO={ao} SSR={ssr if ao == "1" else "0"}')
    print(f'GOW93 reflection_pass=preserved mirrors_ssr_off={int(no_reflections)}')
    print(f'GOW86 model_lod={model}')
    print(f'GOW63 eboot DOF_camera={dof}')
    print(f'Bachata S4 0.2.8 | 39-bit map=0x4b80000000 | fog_off={fog} shadows={shadows}')
    for at,old,new in writes:
        print(f'Validated RVA {at:#x} -> {new.hex()}')
    tmp = target.with_suffix('.tmp')
    tmp.write_bytes(data)
    tmp.replace(target)
    print(f'GOW2018 {title} {version} verified | FPS={fps} resolution={resolution} disable_TAA_sharpness={low} writes={len(writes)}')

if __name__ == '__main__':
    try:
        if sys.argv[1] == '--check-version':
            check_version(Path(sys.argv[2]), Path(sys.argv[3]))
        else:
            build(Path(sys.argv[1]), Path(sys.argv[2]), *sys.argv[3:])
    except (ValueError, OSError, struct.error, IndexError) as error:
        sys.exit(f'GOW2018 patch check failed: {error}')
