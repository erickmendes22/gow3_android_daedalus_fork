"""God of War CUSA07408. Patterns by illusion and TL431 (PS-Game-Patch,
GodOfWar-Orbis.xml). Offsets below are guest RVAs for the verified SELF only.
Mapping, resolution, fog and shadows from Bachata S4 v0.2.8, GodOfWar2018.xml.
https://github.com/JICA98/Bachata-S4/releases/tag/v0.2.8
Source SHA-256: 4bd6dfb7a0ee58d8d2f26d63461de99bc0134d6aae20e769b71293c56bd835ee
"""
import hashlib
from pathlib import Path
import struct
import sys

SHA = '6d9f62874da27d9545b3b215dae82177aae5ec1019d659a3a5de0926a7e548ba'
CALL = bytes.fromhex('e86ef2b300')
SITE = 0x130edd
MODES = {'720p': (1280, 720), '540p': (960, 540), '360p': (640, 360)}


# Model draw groups. The two dispatch paths enter only after the original
# distance and visibility checks. Native streaming, blend and draw submission
# at 0x2fc790 are retained. Offsets are relative to CUSA07408 01.35.
LOD_SCALES = {"1": (0xcf1128,1.125), "2": (0xcecba8,1.25)}

def model_lod(level):
    # Both sites use rcx=count, rax=table, rsi=3*count, xmm1=surface distance.
    # Search backwards in 12-byte rows. Return negative on no match. Only
    # row zero with a nonempty draw range AND a nonempty successor may shift.
    factor,_ = LOD_SCALES[level]
    first = bytes.fromhex("e80a00000085d20f8867010000eb2c89ca488d04b0ffca78204883e80cc5f82e0872f285d27512ffc9740e8b7808663b780a7305e9912a0000c390")
    # The bias helper caps the input at the first transition. It can only
    # select row 0 or 1. Keep the actual outer visibility limits unchanged.
    second = (bytes.fromhex("e84fd5ffff85d20f888c010000eb218b7814663b78167315c5f2590d") +
              struct.pack("<i", factor-0x2fff18) +
              bytes.fromhex("c5f25d480cc5f82e480c0f93c2c39090"))
    yield 0x2fd43d,bytes.fromhex("4889cf8d51ff488d44b0f448ffc7c5f82e08731f48ffcfffca4883c0f44883ff017febe94c01000066662e0f1f84000000000085d20f8839010000"),first
    yield 0x2ffef8,bytes.fromhex("4889cf8d51ff488d44b0f448ffc7c5f82e08731448ffcfffca4883c0f44883ff017febe97101000085d20f8869010000"),second

def verify(path):
    digest = hashlib.sha256(path.read_bytes()).hexdigest()
    if digest != SHA:
        raise ValueError(f'Unsupported eboot SHA-256 {digest}. Expected CUSA07408 01.35')

def plan(fps, resolution, low, fog="0", shadows="all", reflections="auto", ssr="1", ao="1", dof="1", motion="1", grain="1", model="0"):
    if fps not in ('30', '60') or resolution not in (*MODES, 'native') or low not in ('0','1'):
        raise ValueError('Invalid GOW 2018 settings')
    if fog not in ('0','1') or shadows not in ('all','sun','off'):
        raise ValueError('Invalid fog or shadow mode')
    if ssr not in ('0','1') or ao not in ('0','1') or dof not in ('0','1'):
        raise ValueError('Invalid AO, SSR or DOF mode')
    if reflections not in ('auto', '540p', '360p', '288p'):
        raise ValueError('Invalid reflection resolution')
    if motion not in ('0','1') or grain not in ('0','1'):
        raise ValueError('Invalid motion blur or film grain mode')
    if model != "0" and model not in LOD_SCALES:
        raise ValueError('Invalid model detail')
    # Only the 720p main-render mode has validated surface RVAs. The
    # experimental choices never change the main render dimensions.
    # The XML's 0x400000 load base is absent from G3PATCH2 offsets.
    yield 0xcd70d,struct.pack('<Q',0xfaaaa00000),struct.pack('<Q',0x4f80000000)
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
        if resolution == '720p':
            # CUSA07408 01.35 fixed-size mirror and opaque refraction pairs.
            # Change only width and height, preserving format, flags and names.
            rw,rh = (w,h) if reflections == 'auto' else (512,288) if reflections == '288p' else MODES[reflections]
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
    if motion == '0':
        # The renderer reads camera strength * user motion blur at 0x3467cc.
        # Take its native zero-strength branch to 0x347eec, rejoining
        # at 0x346948. Keep motion vectors and temporal consumers intact.
        yield 0x346932, bytes.fromhex('0f84b4150000'), bytes.fromhex('90e9b4150000')
    if grain == '0':
        # Zero the three film-grain coefficients at the final RGB multiplies.
        # Preserve the adjacent float and user profile (including photo mode).
        yield 0x34728a, bytes.fromhex('c5ea59c8c5e259d0c5da59c0'), bytes.fromhex('c5f057c9c5e857d2c5f857c0')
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

def build(game,out,fps,resolution,low,fog="0",shadows="all",reflections="auto", ssr="1", ao="1", dof="1", motion="1", grain="1", model="0"):
    target = out/'patches.bin'
    target.unlink(missing_ok=True)
    verify(game/'eboot.bin')
    writes = list(plan(fps,resolution,low,fog,shadows,reflections,ssr,ao,dof,motion,grain,model))
    data = bytearray(struct.pack('<8sQQ',b'G3PATCH2',0,len(writes)))
    with (out/'boot-linked.bin').open('rb') as boot, (out/'eboot.elf').open('rb') as elf:
        magic,size,entry = struct.unpack('<8sQQ',boot.read(24))
        start = boot.seek(0,2)-size
        if magic != b'G3PROBE5' or entry != 0x19c0 or start <= 0:
            raise ValueError('Wrong linked image')
        verify_link(boot,start)
        if model != "0":
            address,scale=LOD_SCALES[model]
            for f,offset in ((boot,start),(elf,0x4000)):
                f.seek(offset+address)
                if f.read(4)!=struct.pack('<f',scale):
                    raise ValueError('Wrong model LOD constant')
        for at,old,new in writes:
            for f,offset in ((boot,start),(elf,0x4000)):
                f.seek(offset+at)
                if f.read(len(old)) != old:
                    raise ValueError(f'Original bytes mismatch at RVA {at:#x}')
            data.extend(struct.pack('<QQ',at,len(new))+new)
    print(f'GOW62 eboot reflections_requested={reflections} applied={reflections if resolution == "720p" else "auto"} main={resolution} AO={ao} SSR={ssr if ao == "1" else "0"}')
    print(f'GOW post motion={motion} grain={grain} model_lod={model}')
    print(f'GOW63 eboot DOF_camera={dof}')
    print(f'Bachata S4 0.2.8 | 39-bit map=0x4f80000000 | fog_off={fog} shadows={shadows}')
    for at,old,new in writes:
        print(f'Validated RVA {at:#x} -> {new.hex()}')
    tmp = target.with_suffix('.tmp')
    tmp.write_bytes(data)
    tmp.replace(target)
    print(f'GOW2018 CUSA07408 01.35 verified | FPS={fps} resolution={resolution} disable_TAA_sharpness={low} writes={len(writes)}')

if __name__ == '__main__':
    build(Path(sys.argv[1]),Path(sys.argv[2]),*sys.argv[3:])
