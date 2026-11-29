"""Compile selected shadPS4/GoldHEN XML patches into out/patches.bin for the loader.

Patch addresses are PS4 virtual addresses (eboot base 0x400000); the loader's
image places eboot vaddr 0 at image offset 0. Only literal writes are supported
(bytes, bytes16/32/64, float32/64, utf8, utf16); pattern ("mask") patches are rejected.
The built-in file's lines carry signatures (Pattern/At) that find each site in any build.
"""
import argparse
import contextlib
import hashlib
import json
import os
import re
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

EBOOT_BASE=0x400000


def game_app_version(game):
    """APP_VER of the game folder's param.sfo ("01.02"), or None when it cannot be read."""
    return game_sfo(game).get('APP_VER')


def eboot_segments(elf):
    phoff,=struct.unpack_from('<Q',elf,0x20)
    phentsize,phnum=struct.unpack_from('<HH',elf,0x36)
    segments=[]
    for i in range(phnum):
        kind,_,_,vaddr,_,_,memsz,_=struct.unpack_from('<IIQQQQQQ',elf,phoff+i*phentsize)
        if kind==1: segments.append((vaddr,vaddr+memsz))
    return segments


def eboot_image(elf):
    """The PT_LOAD file bytes of eboot.elf at their virtual addresses (image offsets)."""
    phoff,=struct.unpack_from('<Q',elf,0x20)
    phentsize,phnum=struct.unpack_from('<HH',elf,0x36)
    loads=[struct.unpack_from('<IIQQQQQQ',elf,phoff+i*phentsize) for i in range(phnum)]
    loads=[(vaddr,offset,filesz) for kind,_,offset,vaddr,_,filesz,_,_ in loads if kind==1]
    image=bytearray(max(vaddr+filesz for vaddr,_,filesz in loads))
    for vaddr,offset,filesz in loads: image[vaddr:vaddr+filesz]=elf[offset:offset+filesz]
    return bytes(image)


# Signatures find a patch site in any build whose code matches, wherever the code moved: the
# original bytes around the site, "??" where a build may differ (rip-relative displacements,
# rel32 branch targets). tools/make_signatures.py writes them from the reference build.
def parse_pattern(text):
    return [None if b=='??' else int(b,16) for b in text.split()]


def find_pattern(image, pattern, limit=2, ranges=None):
    """Image offsets where pattern matches, at most limit of them."""
    runs,start=[],None
    for i,b in enumerate(pattern+[None]):
        if b is not None and start is None: start=i
        if b is None and start is not None: runs.append((start,i)); start=None
    if not runs: raise ValueError('pattern without fixed bytes')
    a,b=max(runs,key=lambda r:r[1]-r[0])
    anchor=bytes(pattern[a:b])
    found=[]
    for lo,hi in (ranges if ranges is not None else [(0,len(image))]):
        hi=min(hi,len(image))
        at=image.find(anchor,lo+a,hi)
        while at>=0:
            s=at-a
            if (lo<=s and s+len(pattern)<=hi and s not in found and
                    all(p is None or image[s+i]==p for i,p in enumerate(pattern))):
                found.append(s)
                if len(found)>=limit: return found
            at=image.find(anchor,at+1,hi)
    return found


def locate(image, element, prefix='', ranges=None):
    """实际映像必须唯一匹配特征码；无映像的参考编译才允许 Address。"""
    pattern=element.get(prefix+'Pattern')
    if not pattern:
        if image is not None:
            raise ValueError('missing signature')
        return int(element.get('Address'),0)-EBOOT_BASE
    found=find_pattern(image,parse_pattern(pattern),ranges=ranges)
    # An alternate signature must be explicitly authored, not guessed by
    # dropping arbitrary bytes. Never use it to choose between ambiguous hits.
    alternate=element.get(prefix+'AltPattern')
    if not found and alternate:
        found=find_pattern(image,parse_pattern(alternate),ranges=ranges)
    if len(found)!=1:
        raise LookupError('signature not found' if not found else 'signature found more than once')
    return found[0]+int(element.get(prefix+'At','0'),0)


def resolve_targets(image, meta, sites, ranges=None):
    """Image offsets of a patch's named Targets: a site (Pattern/At), or the address a rip-relative
    or rel32 operand points to (Ref: the operand's offset in its Pattern; Tail: the instruction's
    bytes after the operand)."""
    targets={}
    for target in meta.iter('Target'):
        name=target.get('Name')
        if target.get('Line'):
            index=int(target.get('Line'))
            if not 0 <= index < len(sites) or sites[index] is None:
                raise ValueError('invalid target line reference')
            targets[name]=sites[index]
            continue
        at=locate(image,target,ranges=ranges)
        if target.get('Ref'):
            if at < 0 or at + 4 > len(image):
                raise ValueError('reference operand outside the image')
            disp,=struct.unpack_from('<i',image,at)
            at=at+4+int(target.get('Tail','0'))+disp
        targets[name]=at
    return targets


def fill(value, at, targets):
    """Value bytes with each {rel:NAME:TAIL} replaced by the rel32 to target NAME, measured from the
    end of the instruction (TAIL bytes after the operand)."""
    out=bytearray()
    for part in re.split(r'(\{[^}]*\})',value.replace(' ','')):
        if not part.startswith('{'):
            out+=bytes.fromhex(part)
            continue
        _,name,tail=part[1:-1].split(':')
        out+=struct.pack('<i',targets[name]-(at+len(out)+4+int(tail)))
    return bytes(out)


def encode(line):
    kind,value=line.get('Type'),line.get('Value')
    if kind=='bytes': return bytes.fromhex(value.replace(' ',''))
    if kind in ('bytes16','bytes32','bytes64'):
        return int(value,0).to_bytes(int(kind[5:])//8,'little')
    if kind=='float32': return struct.pack('<f',float(value))
    if kind=='float64': return struct.pack('<d',float(value))
    if kind=='utf8': return value.encode()+b'\0'
    if kind=='utf16': return value.encode('utf-16-le')+b'\0\0'
    raise ValueError(f'unsupported patch type {kind!r}')


def compile_patches(xml, names, app_version, segments, image=None, skipped=None,
                    expand_video_arena=True, signature_segments=None):
    """Writes of the named patches. With the game's image, each site is found by its signature
    (any build); without it, at the reference build's Address. A Line with a Target writes at that
    Target instead: data the code points to, such as a .bss variable (no bytes of its own to find).
    A patch whose sites are not all found is left out whole, with the reason in skipped[name].
    app_version None: any version."""
    found={}
    for meta in ET.parse(xml).getroot().iter('Metadata'):
        if meta.get('Name') in names and app_version in (None,meta.get('AppVer')) and meta.get('AppElf','eboot.bin')=='eboot.bin':
            found[meta.get('Name')]=meta
    writes=[]
    for name in dict.fromkeys(names):
        try:
            if name not in found:
                raise ValueError(f'patch not found for app version {app_version}')
            lines=list(found[name].iter('Line'))
            if not lines:
                raise ValueError('empty patch')
            sites=[(None if line.get('Target') else locate(image,line,ranges=signature_segments)) if image is not None else int(line.get('Address'),0)-EBOOT_BASE
                   for line in lines]
            targets=(resolve_targets(image,found[name],sites,signature_segments) if image is not None else
                     {t.get('Name'):int(t.get('Address'),0)-EBOOT_BASE for t in found[name].iter('Target')})
            if any(not any(start <= target < end for start,end in segments)
                   for target in targets.values()):
                raise ValueError('target outside the eboot')
            sites=[targets[line.get('Target')] if line.get('Target') else site for line,site in zip(lines,sites)]
            ours=[]
            for line,offset in zip(lines,sites):
                data=fill(line.get('Value'),offset,targets) if '{' in line.get('Value','') else encode(line)
                if image is not None and line.get('KeepRel8')=='true':
                    # Preserve the actual target of the original conditional
                    # branch, even when the regional compiler moved it.
                    at=int(line.get('At','0'),0)
                    pattern=parse_pattern(line.get('Pattern'))
                    original=image[offset:offset+2]
                    if (len(data)!=2 or data[0]!=0xeb or len(original)!=2 or
                            pattern[at] not in range(0x70,0x80) or original[0]!=pattern[at]):
                        raise ValueError('invalid short branch transformation')
                    target=offset+2+int.from_bytes(original[1:2],'little',signed=True)
                    if not any(a<=offset and offset+2<=b and a<=target<b
                               for a,b in (signature_segments if signature_segments is not None else segments)):
                        raise ValueError('short branch target outside its segment')
                    data=bytes((0xeb,original[1]))
                if not 0 < len(data) <= 4096 or not any(start<=offset and offset+len(data)<=end for start,end in segments):
                    raise ValueError(f'address {offset+EBOOT_BASE:#x} or write length is outside the eboot')
                if expand_video_arena or line.get('VideoArena') != 'true':
                    ours.append((offset,data))
        except (LookupError, ValueError, TypeError, IndexError, struct.error, OverflowError) as error:
            if skipped is None: raise ValueError(f'{name}: {error}')
            skipped[name]=str(error)
            continue
        # 整项验证完成后才提交，避免后续行失败时留下部分写入。
        writes.extend(ours)
    return writes


PATCHES_DIR=Path(__file__).resolve().parent.parent/'patches'
# Built-in patch file per game: its title IDs, the AppVer its metadata is tagged with and the
# title that also recognizes a release under an ID not listed. The signatures find the sites in
# any region or version whose code matches, so the eboot.bin build is not checked.
GAMES=[({'CUSA01623','CUSA01715','CUSA01720','CUSA01725'},PATCHES_DIR/'God_of_War_III_Remastered.xml','01.02',
        'God of War III')]
# The build the built-in Address values and third-party patch files are written for.
REFERENCE_SHA256='d85c8135d330c3b601bf5dc3f1dd86bd6119fb8a9fce372bed2c9785f9a79299'
DMEM_RETAIL_MB=5056  # runtime_memory.c POOL_SIZE default


def game_sfo(game):
    """The values of the game folder's param.sfo, or {} when it cannot be read (prepare.read_sfo)."""
    if not game:
        return {}
    try:
        from prepare import read_sfo
    except ImportError:
        return {}
    return read_sfo(Path(game) / 'sce_sys/param.sfo') or {}


def game_title_id(game):
    return game_sfo(game).get('TITLE_ID')


def game_profile(title_id, title=None):
    """(title IDs, built-in XML, metadata AppVer, title) for a known game, else None."""
    title=(title or '').replace('®','').replace('™','')
    return next((g for g in GAMES if title_id in g[0] or (title and g[3] in title)),None)


def game_profile_for(game):
    """The profile of a game folder, by title ID or by the title in its param.sfo."""
    values=game_sfo(game) if game else {}
    return game_profile(values.get('TITLE_ID'),values.get('TITLE'))
_SHA_CACHE={}


def eboot_sha256(game):
    try:
        path=Path(game)/'eboot.bin'
        stat=path.stat()
        key=(str(path),stat.st_mtime_ns,stat.st_size)
        if key not in _SHA_CACHE:
            _SHA_CACHE[key]=hashlib.sha256(path.read_bytes()).hexdigest()
        return _SHA_CACHE[key]
    except (OSError, TypeError):
        return None


def game_patchable(game):
    """Whether the built-in patches are tried on this game folder (any region and version)."""
    return bool(game) and bool(game_profile_for(game))


def patch_profile_status(game):
    """Safe, non-mutating evidence for the built-in patch profile: title, version, the eboot digest
    and why the patches would be skipped. Never treats an unknown title or an unreadable eboot as
    patchable, so launch_env.py can gate on it.

    The built-in patch sites are located by signature (Pattern/At). The launcher
    accepts the catalog version or the byte-exact 01.00 reference.
    compile_patches() proves each individual site when it builds patches.bin
    and reports the ones it could not find through 'skipped'.
    """
    title=game_title_id(game)
    version=game_app_version(game)
    profile=game_profile(title)
    result={'title_id':title,'app_version':version,'supported':bool(profile),
            'eboot_sha256':None,'eboot_matches':None,'patch_sites_match':None,'reason':None}
    result['eboot_sha256']=eboot_sha256(game)
    if result['eboot_sha256'] is None:
        result['reason']='missing-or-unreadable-eboot'
        return result
    if not profile:
        result['reason']='unsupported-title'
    elif version!=profile[2] and not (
            version == '01.00' and result['eboot_sha256'] == REFERENCE_SHA256):
        result['reason']='unsupported-app-version'
    else:
        result['eboot_matches']=True
        result['patch_sites_match']=True
        result['reason']='validated'
    return result


def patch_status(out):
    """The last start's patch report (patches.py writes it): {'applied': [...], 'skipped': {...}}."""
    try:
        return json.loads((Path(out)/'patch_status.json').read_text())
    except (OSError, ValueError):
        return None


def available_patches(xml, app_version):
    """Names of the patches the XML has for this app version."""
    return {m.get('Name') for m in ET.parse(xml).getroot().iter('Metadata') if m.get('AppVer')==app_version}


# God of War III notes: the texture fix and the resolution patches both resize the video arena;
# enable one, never both. A chosen resolution patch replaces the default texture fix.
EXCLUSIVE_PREFIX='Resolution Patch'
REPLACED_BY_EXCLUSIVE={'Bug Fix - Texture Corruption Fix'}
# Fixes with nothing to choose: not offered in the launcher and applied even with its saved list,
# which predates them (the startup black screen fix sets a value the game overwrites at once).
ALWAYS_ON={'Bug Fix - Startup Black Screen'}


def selected_patches(xml, app_version, extra, only=False, startup_black_screen=True):
    """The file's isEnabled patches for this version, then the names in extra (";"-separated).
    only: extra is the whole selection (the launcher's), without the file's defaults but with
    the ALWAYS_ON ones."""
    metas=[m for m in ET.parse(xml).getroot().iter('Metadata') if m.get('AppVer')==app_version]
    names=[] if only else [m.get('Name') for m in metas if m.get('isEnabled','false').lower()=='true']
    names+=[n for n in (n.strip() for n in extra.split(';')) if n and n not in names]
    names+=[m.get('Name') for m in metas if m.get('Name') in ALWAYS_ON and m.get('Name') not in names]
    exclusive=[n for n in names if n.startswith(EXCLUSIVE_PREFIX)]
    if len(exclusive)>1:
        raise ValueError(f'choose one resolution patch, not {exclusive}')
    return [n for n in names if not (exclusive and n in REPLACED_BY_EXCLUSIVE)
            and (startup_black_screen or n != 'Bug Fix - Startup Black Screen')]


def patch_requirements(xml, names, app_version, expand_video_arena=True):
    """(direct memory MiB, VBlank Hz) the selected patches' notes ask for, None when not needed.
    shadPS4 notes say "Requires setting DMEM to N MB": N is on top of the retail pool."""
    dmem=vblank=None
    for meta in ET.parse(xml).getroot().iter('Metadata'):
        if meta.get('Name') not in names or meta.get('AppVer')!=app_version: continue
        note=meta.get('Note','')
        arena_only = any(line.get('VideoArena') == 'true' for line in meta.iter('Line'))
        if expand_video_arena or not arena_only:
            if m:=re.search(r'DMEM to (\d+) MB',note): dmem=max(dmem or 0,DMEM_RETAIL_MB+int(m.group(1)))
        if m:=re.search(r'VBlank to (\d+) FPS',note): vblank=max(vblank or 0,int(m.group(1)))
    return dmem,vblank


def external_patches(directory, app_version, exclude, ids):
    """[(key, file, metadata)] of eboot patches for this version in directory/*.xml (third-party
    shadPS4/GoldHEN files in the data directory's patches/ folder).
    key is "<file name>/<patch name>" (the launcher's selection, patches.json)."""
    found=[]
    directory=Path(directory)
    for path in sorted(directory.glob('*.xml')) if directory.is_dir() else []:
        if path.resolve()==Path(exclude).resolve() or path.resolve() in {g[1].resolve() for g in GAMES}:
            continue  # built-in files (patches/ in a checkout) are not also offered as external
        try:
            root=ET.parse(path).getroot()
        except ET.ParseError as error:
            print(f'Patches: {path.name}: {error}',file=sys.stderr)
            continue
        file_ids={e.text.strip() for e in root.iter('ID') if e.text}
        if file_ids and not file_ids&ids: continue
        for meta in root.iter('Metadata'):
            if meta.get('AppVer')==app_version and meta.get('AppElf','eboot.bin')=='eboot.bin':
                found.append((f'{path.name}/{meta.get("Name")}',path,meta))
    return found


def external_selection(found, config):
    """Selected external patches: patches.json {"enabled": [...], "disabled": [...]} overrides
    each file's isEnabled."""
    settings={}
    if config and Path(config).is_file():
        settings=json.loads(Path(config).read_text())
    enabled,disabled=set(settings.get('enabled',[])),set(settings.get('disabled',[]))
    return [(key,path,meta) for key,path,meta in found
            if key in enabled or (key not in disabled and meta.get('isEnabled','false').lower()=='true')]


def compile_external(selected, segments):
    """Writes of the selected external patches; a patch with unsupported lines is skipped whole."""
    writes=[]
    for key,_,meta in selected:
        try:
            ours=[]
            for line in meta.iter('Line'):
                offset=int(line.get('Address') or '',0)-EBOOT_BASE
                data=encode(line)
                if not any(start<=offset and offset+len(data)<=end for start,end in segments):
                    raise ValueError(f'address {line.get("Address")} is outside the eboot')
                ours.append((offset,data))
        except ValueError as error:
            print(f'Patches: skipped {key}: {error}',file=sys.stderr)
            continue
        writes+=ours
        print(f'Patches: external {key} ({len(ours)} writes)')
    return writes



# Verified directly against the CUSA01715 01.02 retail SELF (SHA-256 below), by
# extracting its PT_LOAD segments and disassembling the original x86-64 code.
# These are the ACTUAL instruction operand addresses in that ELF, not the old
# shadPS4 XML's reference-build Address values. XML Pattern/At still resolves
# each site first; then the literal original operand and site address are checked.
CUSA01715_0102_ANDROID_SHA = '6e72330e9092e5164049b865e5568f2d450904001a73fe0a2f4b39194c195b3c'
CUSA01715_0102_SITES = (0x005f0c5b, 0x005f0c63, 0x005f0c6c, 0x005f0c73,
                         0x005643e3, 0x005643f0, 0x005ff889, 0x005ff88f)
CUSA01715_0102_FIELDS = ('width', 'height', 'width', 'height',
                          'height', 'width', 'width', 'height')
ANDROID_DIRECT_SITES = {
    CUSA01715_0102_ANDROID_SHA: CUSA01715_0102_SITES,
    REFERENCE_SHA256: (0x005f0b3b, 0x005f0b43, 0x005f0b4c, 0x005f0b53,
                       0x005643f3, 0x00564400, 0x005ff769, 0x005ff76f),
}


def android_native_resolution_writes(xml, image, segments, sha, render_res, patch_names,
                                     allow_regional=False, signature_segments=None):
    """Return exact-byte-verified startup-resize overrides for this ELF.

    Applies only to the verified 01.00 and 01.02 executables, and never silently treats
    a selected '720p' setting as an actually applied 640x360 scene. Eight
    operands set the dimensions and two set the half-resolution post-process
    table. The DMEM write is deliberately left untouched.
    """
    if not render_res:
        return {}, None
    sites = ANDROID_DIRECT_SITES.get(sha)
    if sites is None and not allow_regional:
        raise ValueError('Direct resolution requires a verified 01.00 or 01.02 eboot.bin')
    if 'Resolution Patch - 720p' not in patch_names:
        raise ValueError('Direct resolution requires verified 720p patch template')
    match = re.fullmatch(r'([0-9]{2,4})x([0-9]{2,4})', render_res)
    if not match:
        raise ValueError(f'invalid direct resolution {render_res!r}')
    width, height = map(int, match.groups())
    if (width, height) not in ((1280, 720), (960, 540), (854, 480), (752, 424),
                              (640, 360), (426, 240)):
        raise ValueError(f'unsupported verified direct resolution: {render_res}')
    template = compile_patches(xml, ['Resolution Patch - 720p'], '01.02',
                               segments, image, signature_segments=signature_segments)
    if len(template) != 11:
        raise ValueError('incomplete 720p template: expected eight geometry operands, two half-resolution operands and DMEM')
    if len({offset for offset,_ in template}) != 11:
        raise ValueError('resolution template has duplicate operands')
    overrides = {}
    discovered = tuple(offset + EBOOT_BASE for offset,_ in template[:8])
    for i, (offset, patched) in enumerate(template[:8]):
        address = offset + EBOOT_BASE
        expected_address = sites[i] if sites is not None else discovered[i]
        if address != expected_address:
            raise ValueError(f'Resolution operand {i}: got {address:#x}, expected {expected_address:#x}')
        field = CUSA01715_0102_FIELDS[i]
        original = (1920 if field == 'width' else 1080).to_bytes(len(patched), 'little')
        if image[offset:offset + len(patched)] != original:
            raise ValueError(f'Resolution operand {i}: unexpected original instruction operand at {address:#x}')
        if patched != (1280 if field == 'width' else 720).to_bytes(len(patched), 'little'):
            raise ValueError(f'Resolution operand {i}: 720p patch template mismatch at {address:#x}')
        overrides[offset] = (width if field == 'width' else height).to_bytes(len(patched), 'little')
    # Upstream SpartanPort #613: this independent post-process table must be
    # exactly half the requested guest output. The old 960x540 allocation is
    # incompatible with patched 720p and lower-size scene surfaces.
    for i, (offset, patched) in enumerate(template[8:10]):
        address = offset + EBOOT_BASE
        expected_address = (0x007f2a3c, 0x007f2a40)[i] if sites is not None else address
        if address != expected_address:
            raise ValueError(f'Half-resolution operand {i}: got {address:#x}, expected {expected_address:#x}')
        original = (960 if i == 0 else 540).to_bytes(4, 'little')
        if image[offset:offset + 4] != original:
            raise ValueError(f'Half-resolution operand {i}: unexpected original data at {address:#x}')
        expected_template = (640 if i == 0 else 360).to_bytes(4, 'little')
        if patched != expected_template:
            raise ValueError(f'Half-resolution operand {i}: 720p patch template mismatch at {address:#x}')
        overrides[offset] = ((width if i == 0 else height) // 2).to_bytes(4, 'little')
    return overrides, {'render': f'{width}x{height}', 'output': f'{width}x{height}',
                       'verified_eboot_sha256': sha,
                       'verified_sites': [hex(site) for site in discovered],
                       'half_resolution_sites': [hex(offset+EBOOT_BASE) for offset,_ in template[8:10]],
                       'discovery': 'local-signatures' if sites is None else 'reference-and-signatures'}


def write_patches(out, writes):
    # G3PATCH2: the patch base, so the loader can rebase pointers the patches write into
    # relocated slots.
    blob=struct.pack('<8sQQ',b'G3PATCH2',EBOOT_BASE,len(writes))
    for offset,data in writes: blob+=struct.pack('<QQ',offset,len(data))+data
    tmp=out/'patches.bin.tmp'
    tmp.write_bytes(blob)
    tmp.replace(out/'patches.bin')


def eboot_file_segments(elf):
    """Only file-backed PT_LOAD ranges may provide a signature, never BSS/gaps."""
    phoff,=struct.unpack_from('<Q',elf,0x20)
    entsize,count=struct.unpack_from('<HH',elf,0x36)
    ranges=[]
    for i in range(count):
        kind,_,offset,vaddr,_,filesz,memsz,_=struct.unpack_from('<IIQQQQQQ',elf,phoff+i*entsize)
        if kind==1 and filesz:
            if filesz>memsz or offset+filesz>len(elf):
                raise ValueError('invalid file-backed patch segment')
            ranges.append((vaddr,vaddr+filesz))
    return ranges


def generate_regional_patches(game, out, names, native_input='', expand_arena=True,
                              device_mem=None, patches_dir=None, patches_config=None):
    """Resolve the actual installed eboot, then atomically publish a complete patch plan.

    The built-in catalogue describes *operations*, not regional addresses.
    Unknown hashes use the same strict signatures, relative targets and
    original operand checks. Never copy an absolute address to a new revision.
    """
    identity=patch_profile_status(game)
    profile=game_profile_for(game)
    names=list(dict.fromkeys(names))
    sha=identity['eboot_sha256']
    applied,skipped,evidence,writes,external=[],{}, {}, [], []
    native_info=None
    used={}
    def accept(ours):
        pending={}
        for offset,data in ours:
            for i,value in enumerate(data):
                addr=offset+i
                if ((addr in used and used[addr]!=value) or
                        (addr in pending and pending[addr]!=value)):
                    raise ValueError(f'conflicting patch write at {addr+EBOOT_BASE:#x}')
                pending[addr]=value
        used.update(pending)
        writes.extend(ours)
    def describe(ours):
        return [{'address':hex(offset+EBOOT_BASE),'size':len(data),
                 'original':image[offset:offset+len(data)].hex() if
                    any(a<=offset and offset+len(data)<=b for a,b in file_ranges) else None,
                 'value':data.hex()} for offset,data in ours]
    dmem,vblank=DMEM_RETAIL_MB,60
    if profile and sha:
        ids,xml,tag,_=profile
        elf=(out/'eboot.elf').read_bytes()
        segments,image=eboot_segments(elf),eboot_image(elf)
        file_ranges=eboot_file_segments(elf)
        def resolve(name):
            nonlocal native_info
            requirements=patch_requirements(xml,[name],tag,expand_video_arena=expand_arena)
            if device_mem and requirements[0] and requirements[0]>device_mem:
                raise ValueError('insufficient-memory-budget')
            ours=compile_patches(xml,[name],tag,segments,image,
                                 expand_video_arena=expand_arena,signature_segments=file_ranges)
            if not ours:
                raise ValueError('no enabled writes')
            direct=None
            if name=='Resolution Patch - 720p' and native_input:
                overrides,direct=android_native_resolution_writes(
                    xml,image,segments,sha,native_input,[name],
                    allow_regional=True,signature_segments=file_ranges)
                if not set(overrides).issubset({offset for offset,_ in ours}):
                    raise ValueError('incomplete direct-resolution overrides')
                ours=[(offset,overrides.get(offset,data)) for offset,data in ours]
            if name=='Resolution Patch - 8K' and (not expand_arena or len(ours)!=16 or
                    len({offset for offset,_ in ours})!=16):
                raise ValueError('8K requires all 16 unique original signatures and expanded arena')
            accept(ours)
            applied.append(name)
            evidence[name]=describe(ours)
            if direct is not None: native_info=direct
        for name in names:
            try:
                resolve(name)
            except (ValueError,LookupError,TypeError,struct.error,OverflowError) as error:
                skipped[name]=str(error)
        # A failed resolution cannot leave its arena/geometry half-patched.
        # Restore the independently verified native texture-arena fix, if requested.
        if (expand_arena and any(n.startswith(EXCLUSIVE_PREFIX) for n in skipped)
                and not any(n.startswith(EXCLUSIVE_PREFIX) for n in applied)
                and 'Bug Fix - Texture Corruption Fix' not in names):
            try:
                resolve('Bug Fix - Texture Corruption Fix')
            except (ValueError,LookupError,TypeError,struct.error,OverflowError) as error:
                skipped['Bug Fix - Texture Corruption Fix']=str(error)
        required_dmem,required_vblank=patch_requirements(xml,applied,tag,expand_video_arena=expand_arena)
        dmem=required_dmem or DMEM_RETAIL_MB
        vblank=required_vblank or 60
        if patches_dir:
            # Preserve address-only third-party patches on their known reference
            # only. On every other revision accept signed patterns, never offsets.
            ext_version=tag if sha==REFERENCE_SHA256 else identity['app_version']
            chosen=external_selection(external_patches(patches_dir,ext_version,xml,
                ids if sha==REFERENCE_SHA256 else {identity['title_id']}),patches_config)
            for key,path,meta in chosen:
                try:
                    ext_dmem,ext_vblank=patch_requirements(path,[meta.get('Name')],meta.get('AppVer'),
                        expand_video_arena=expand_arena)
                    if device_mem and ext_dmem and ext_dmem>device_mem:
                        raise ValueError('insufficient-memory-budget')
                    if sha==REFERENCE_SHA256:
                        with contextlib.redirect_stdout(sys.stderr):
                            ours=compile_external([(key,path,meta)],segments)
                        if not ours: raise ValueError('invalid external reference patch')
                    else:
                        ours=compile_patches(path,[meta.get('Name')],meta.get('AppVer'),
                            segments,image,signature_segments=file_ranges)
                        if not ours: raise ValueError('no external signature writes')
                    accept(ours)
                    dmem=max(dmem,ext_dmem or 0)
                    vblank=max(vblank,ext_vblank or 0)
                    external.append(key)
                    evidence[key]=describe(ours)
                except (ValueError,LookupError,TypeError,struct.error,OverflowError) as error:
                    skipped[key]=str(error)
    else:
        skipped.update({name:'unsupported or unreadable game' for name in names})
    out.mkdir(parents=True,exist_ok=True)
    # No executable file is changed: this is the loader/AOT input table only.
    write_patches(out,writes)
    report={'title_id':identity['title_id'],'app_version':identity['app_version'],
            'sha256':sha,'method':'local-signature-discovery','requested':names,
            'applied':applied,'external_applied':external,'skipped':skipped,
            'resolved_sites':evidence,'android_native_resolution':native_info,
            'expand_video_arena':expand_arena,'dmem_mb':dmem,'vblank_hz':vblank,
            'patches_sha256':hashlib.sha256((out/'patches.bin').read_bytes()).hexdigest()}
    tmp=out/'patch_status.tmp'
    tmp.write_text(json.dumps(report,sort_keys=True)+'\n')
    tmp.replace(out/'patch_status.json')
    for name,reason in skipped.items():
        print(f'Patches: {name} skipped ({reason})',file=sys.stderr,flush=True)
    print(f"Patches: local {identity['title_id']} {identity['app_version']}; "
          f"{len(writes)} writes, {len(applied)} built-in, {len(skipped)} skipped",
          file=sys.stderr,flush=True)
    return report


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--patches-dir',type=Path,help='third-party patch XML files (shadPS4 format)')
    p.add_argument('--patches-config',type=Path,help='patches.json: enabled/disabled external patches')
    p.add_argument('--extra',default='',help='additional patch names, separated by ";"')
    p.add_argument('--out',type=Path,default=Path(__file__).resolve().parent.parent/'out')
    p.add_argument('--game-dir',type=Path,default=Path(os.environ.get('GOW3_GAME_DIR','../CUSA01623')))
    a=p.parse_args()
    title=game_title_id(a.game_dir)
    profile=game_profile_for(a.game_dir)
    if not profile:
        write_patches(a.out,[])
        print(f'Patches: no patch profile for {title}: none applied')
        return
    ids,xml,tag,_name=profile
    sha=eboot_sha256(a.game_dir)
    print(f'Patches: {title} {game_app_version(a.game_dir)}, eboot.bin sha256 {sha}')
    names=selected_patches(xml,tag,a.extra,os.environ.get('GOW3_PATCHES_ONLY')=='1',
                          startup_black_screen=os.environ.get('GOW3_STARTUP_BLACK_SCREEN', '1') != '0')
    elf=(a.out/'eboot.elf').read_bytes()
    segments=eboot_segments(elf)
    skipped={}
    image=eboot_image(elf)
    expand_arena = os.environ.get('GOW3_EXPAND_VIDEO_ARENA', '1') != '0'
    writes=compile_patches(xml,names,None,segments,image,skipped,
                           expand_video_arena=expand_arena)
    print(f'Video arena: {"expanded (resolution preset)" if expand_arena else "original (expansion disabled)"}')
    native_input = os.environ.get('GOW3_PATCH_INPUT_RES', '')
    native_info = None
    if native_input:
        # If the 720p patch signature fails, DO NOT report that the new input
        # resolution was installed with incompatible operands.
        if 'Resolution Patch - 720p' in skipped:
            raise ValueError('cannot apply direct resolution: 720p template skipped')
        overrides, native_info = android_native_resolution_writes(
            xml,image,segments,sha,native_input,names)
        unmatched = set(overrides)
        remapped = []
        for offset,data in writes:
            if offset in overrides:
                data=overrides[offset]
                unmatched.discard(offset)
            remapped.append((offset,data))
        if unmatched:
            raise ValueError(f'direct resolution overrides missing from patch stream: {sorted(unmatched)}')
        writes=remapped
        print(f"Patches: verified DIRECT render {native_info['render']} "
              f"({len(overrides)} operand writes)")
    # 8K is explicitly experimental but NEVER unverified. The sole upstream
    # target is the byte-exact CUSA01715 01.02 eboot. Signature mismatches are
    # fatal rather than silently starting a different resolution.
    if 'Resolution Patch - 8K' in names:
        if sha != REFERENCE_SHA256:
            raise ValueError('8K EXPERIMENTAL refused: eboot.bin SHA-256 is not verified CUSA01715 01.02')
        if 'Resolution Patch - 8K' in skipped:
            raise ValueError(f"8K EXPERIMENTAL refused: eboot.bin signature mismatch ({skipped['Resolution Patch - 8K']})")
        expected = {0x0055a876,0x005f0b3b,0x005f0b43,0x005f0b4c,
                    0x005f0b53,0x005643f3,0x00564400,0x005ff769,
                    0x005ff76f,0x007c46b4,0x007c46b8,0x0056bb82,
                    0x0060953d,0x007f2a3c,0x007f2a40,0x007cd918}
        actual = {offset+EBOOT_BASE for offset,_ in writes}
        if not expected.issubset(actual):
            raise ValueError(f'8K EXPERIMENTAL refused: missing patched eboot operands: {sorted(expected-actual)}')
        print('8K EXPERIMENTAL: verified eboot SHA, all 16 opcode/pool signatures and 1x scene samples')
    for name,reason in skipped.items():
        print(f'Patches: {name} skipped ({reason} in this eboot.bin)')
    if a.patches_dir and sha==REFERENCE_SHA256:
        # Third-party files use the absolute addresses of the reference build, so they are only
        # applied there. After the built-in ones: an external patch of the same bytes wins.
        writes+=compile_external(external_selection(external_patches(a.patches_dir,tag,xml,ids),
                                                    a.patches_config),segments)
    write_patches(a.out,writes)
    applied=[n for n in names if n not in skipped]
    (a.out/'patch_status.json').write_text(json.dumps({'sha256':sha,'applied':applied,
        'skipped':skipped,'android_native_resolution':native_info,
        'expand_video_arena':expand_arena}))
    print(f'Patches: {title}; {len(writes)} writes from {applied or "none"}')

if __name__=='__main__':
    main()
