"""Generate FSR-only SPIR-V edits from the linked, pinned SDK. No shader blobs in git."""
import hashlib
import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path


def unpack(blob):
    return struct.unpack('<%dI' % (len(blob)//4), blob)


def pack(words):
    return struct.pack('<%dI' % len(words), *words)


def decode(words):
    i = 5
    while i < len(words):
        n = words[i] >> 16
        if not n or i+n > len(words):
            raise ValueError("invalid SPIR-V length")
        yield (words[i] & 65535, *words[i+1:i+n])
        i += n


def accumulate(r):
    idx = [i for i,x in enumerate(r) if x[0] == 95][1:17]
    d = {x[2]: x for x in r if x[0] in (12,43,44,80,81,86,128)}
    # The centre has no OpIAdd. Identify it directly from the extract.
    def component(a):
        high = d[a]
        low = d[high[6]]
        ext = d[low[5]]
        assert high[4] == 42 and low[4] == 39 and ext[0] == 81
        return high,low,ext
    base = component(d[r[idx[5]][4]][3])[2][3]
    axes, groups, ids = {}, [], []
    for i in idx:
        f = r[i]
        coord = d[f[4]]
        xy = []
        for axis,a in enumerate(coord[3:]):
            high,low,ext = component(a)
            assert ext[4] == axis
            offset = 0
            if ext[3] != base:
                add = d[ext[3]]
                assert add[0] == 128 and add[3] == base
                offset = d[d[add[4]][3+axis]][3]
            key = (axis,offset,high[1],high[5],low[6])
            xy.append(axes.setdefault(key,a))
        group = [(*coord[:3],*xy), f]
        if r[i+1][0] == 115 and r[i+1][3] == f[2]:
            group.append(r[i+1])
        ids.append(group[-1][2])
        groups.append(group)
    assert len(axes) == 8
    mul = [i for i,x in enumerate(r) if x[0] == 142 and x[3] in ids]
    assert [r[i][3] for i in mul] == ids
    assert not any(x[0] in (99,224,225,62) for x in r[idx[0]:mul[-1]])
    # Delay rows 1..3 until the preceding row's final weighted product.
    drop = {x[2] for g in groups for x in g}
    # The first row must follow all four x coordinates, including the
    # final clamp. Later rows share those x values and use their own y.
    insert = dict(zip([idx[3],mul[3],mul[7],mul[11]],range(4)))
    # For analytic Lanczos, match the entire structured diamond modulo
    # local SSA names. Keep the merge label for subsequent predecessors.
    seen, out, reused = {}, [], 0
    diamonds = {}
    skip = 0
    for i,x in enumerate(r):
        if i < skip:
            continue
        if x[0] == 247 and idx[-1] < i < mul[-1]:
            block = r[i:i+15]
            assert [b[0] for b in block] == [247,250,248,249,248,133,12,136,133,12,136,133,249,248,245]
            phi = block[-1]
            # All local IDs are fresh. ExtInst set and literal stay literal.
            local = {b[1]:-j for j,b in enumerate(block) if b[0] == 248}
            key = []
            for j,b in enumerate(block):
                if b[0] in (133,12,136,245):
                    local[b[2]] = -j
                key.append(tuple(local.get(v,v) if k and not (b[0]==12 and k==4)
                                 else v for k,v in enumerate(b)))
            key = tuple(key)
            if key in diamonds:
                out.extend([(249,x[1]),(248,x[1]),(83,phi[1],phi[2],diamonds[key])])
                reused += 1
                skip = i+15
                continue
            diamonds[key] = phi[2]
        if x[0] in (80,95,115) and x[2] in drop:
            pass
        elif x[0] == 88 and idx[-1] < i < mul[-1]:
            key = (x[1],d[x[3]][3:],x[4:])
            if key in seen:
                x = (83,x[1],x[2],seen[key])
                reused += 1
            seen[key] = seen.get(key,x[2])
            out.append(x)
        else:
            out.append(x)
        if i in insert:
            j = 4*insert[i]
            for g in groups[j:j+4]:
                out.extend(g)
    # Guard against advancing a fetch ahead of a coordinate definition.
    position = {x[2]:i for i,x in enumerate(out) if x[0] in (12,61,80,95,115)}
    for group in groups:
        coord,fetch = group[:2]
        assert all(position[a] < position[coord[2]] for a in coord[3:])
        assert position[coord[2]] < position[fetch[2]]
        assert position[fetch[3]] < position[fetch[2]]
    assert reused == 12
    return out,reused


def prepare(r,bound):
    # Fold both loops into one fixed-order reduction. Retain the original
    # strict comparisons and update the secondary depth only on a winner.
    loops = [i for i,x in enumerate(r) if x[0] == 246]
    lo = next(i for i,x in enumerate(r) if x[0] == 249)
    merge = r[loops[1]][1]
    hi = r.index((248,merge))
    body = r[lo:hi]
    def get(op):
        return next(x for x in body if x[0] == op)
    offsets = next(x[3:] for x in r if x[0] == 44 and len(x)==12)
    n,p,z,_ = r[loops[1]-5:loops[1]-1]
    assert n[0] == p[0] == z[0] == 245
    base = p[3]
    fetch = get(95)
    i = body.index(fetch)
    size = body.index(get(176))
    cmp = next(x for x in body if x[0] in (184,186))
    farop = get(12)
    assert cmp[4] == n[2] and farop[5:] == (z[2],cmp[3])
    out = [body[i-1],*body[size-4:size-2],body[size-1]]
    assert [x[0] for x in out] == [61,65,61,124]
    def emit(op,t,*args):
        nonlocal bound
        out.append((op,t,bound,*args))
        bound += 1
        return bound-1
    near = far = pos = None
    for offset in offsets:
        uv = emit(128,p[1],base,offset)
        pix = emit(95,fetch[1],fetch[3],uv,*fetch[5:])
        value = emit(81,n[1],pix,0)
        if near is None:
            near = far = value
            pos = base
            continue
        u = emit(124,body[size-2][1],uv)
        mask = emit(176,get(176)[1],u,get(176)[4])
        valid = emit(155,cmp[1],mask)
        test = emit(cmp[0],cmp[1],value,near)
        win = emit(167,cmp[1],valid,test)
        near = emit(169,n[1],win,value,near)
        pair = emit(80,get(176)[1],win,win)
        pos = emit(169,p[1],pair,uv,pos)
        other = emit(12,z[1],*farop[3:5],far,value)
        far = emit(169,z[1],win,other,far)
    out.extend((83,x[1],x[2],v) for x,v in zip((n,p,z),(near,pos,far)))
    return r[:lo]+out+[(249,merge)]+r[hi:],bound


def modules(data):
    unique = {}
    for m in re.finditer(b'\x03\x02\x23\x07',data):
        start = m.start()
        i = start+20
        while i+4 <= len(data):
            op,n = struct.unpack_from('<HH',data,i)
            if not n or n>2000 or op>6500:
                break
            i += n*4
            if op == 56:
                blob = data[start:i]
                if b'rw_internal_upscaled_color\0' in blob or b'rw_current_luma\0' in blob or b'rw_spd_mip0\0' in blob:
                    unique[hashlib.sha256(blob).digest()] = blob
                break
    return unique


def signature(words):
    h = 14695981039346656037
    for w in words:
        h = ((h ^ w)*1099511628211) & 0xffffffffffffffff
    return h



# This module uses a fixed five-element sorting network, then merges two
# sorted luma neighbourhoods for five iterations. Retain the sorting network.
SPD_HASH = '8ade57eb8a624bc8190959997522375fe326ebe17bc8241ab6953d6f4103a353'


def shading_change(w):
    if hashlib.sha256(pack(w)).hexdigest() != SPD_HASH:
        raise ValueError('unrecognized shading-change kernel')
    r = list(decode(w))
    out = []
    bound = w[3]
    count = 0

    def emit(op, ty, *args):
        nonlocal bound
        out.append((op, ty, bound, *args))
        bound += 1
        return bound - 1

    # IDs below are from the fingerprinted binary. 19 is float, 110 is
    # bool, 472/476 are 0/1, 862 and 896 are the SDK's two sentinels.
    def math(op, *args):
        return emit(12, 19, 1, op, *args)

    def select(test, x, y):
        return emit(169, 19, test, x, y)

    def values(pointer):
        value = next(x[2] for x in reversed(out) if x[:2] == (62, pointer))
        array = next(x for x in reversed(out) if x[:3] == (80, 130, value))
        assert len(array) == 8
        return list(array[3:])

    i = 0
    while i < len(r):
        j = i + 9
        if not (r[i][0] == 249 and j + 59 < len(r) and r[j][0] == 246 and
                r[j+56] == (248, r[j][1])):
            out.append(r[i])
            i += 1
            continue
        assert r[j-5][:2] == (245, 19) and r[j-5][3] == 862
        assert r[j+59][5] == r[j-5][2]
        a, b = values(r[j+3][3]), values(r[j+5][3])
        best = 862
        for step in range(5):
            x, y = a[0], b[0]
            delta = emit(131, 19, x, y)
            active = emit(186, 110, math(4, delta), 909)
            maximum = math(40, x, y)
            ratio = emit(136, 19, math(37, x, y), maximum)
            ratio = select(emit(183, 110, maximum, 472), ratio, 472)
            score = emit(133, 19, math(6, delta), emit(131, 19, 476, ratio))
            nearer = select(emit(184, 110, math(4, score), math(4, best)), score, best)
            # An exact match ends the original loop. Latch the sentinel
            # so no later iteration can restore a nonzero difference.
            keep = emit(167, 110, active, emit(184, 110, best, 896))
            best = select(keep, nearer, 896)
            if step == 4:
                break
            # The SDK tests B against the already advanced A cursor.
            # Each remaining suffix shrinks by one, with no dynamic access.
            left = emit(184, 110, x, y)
            a = [select(left, v, u) for u, v in zip(a, a[1:])]
            right = emit(190, 110, a[0], y)
            b = [select(right, v, u) for u, v in zip(b, b[1:])]
        # Keep the exit block and predecessor of the enclosing selection.
        out.extend([(249, r[j][1]), *r[j+56:j+59], (*r[j+59][:5], best, r[j][1])])
        i = j + 60
        count += 1
    if count != 16:
        raise ValueError('unexpected shading-change loop count')
    return (*w[:3], bound, w[4], *(a for x in out for a in (len(x)<<16 | x[0], *x[1:])))

def axis126(w):
    """Share integer clamps only. Preserve every fetch and floating operation."""
    r = list(decode(w))
    defs = {x[2]:x for x in r if x[0] in (12,43,44,80,81,128)}
    fetches = [x for x in r if x[0] == 95][1:17]
    axes, coords, candidates = {}, {}, set()
    if len(fetches) != 16:
        raise ValueError('history footprint')
    block = {}
    label = None
    for x in r:
        if x[0] == 248:
            label = x[1]
        if x[0] in (12,80,81,128):
            block[x[2]] = label
    for fetch in fetches:
        coord = defs[fetch[4]]
        assert coord[0] == 80 and len(coord) == 5
        parts = []
        for axis, ref in enumerate(coord[3:]):
            hi = defs[ref]
            lo = defs[hi[6]]
            extract = defs[lo[5]]
            assert hi[0] == lo[0] == 12 and hi[4] == 42 and lo[4] == 39
            assert extract[0] == 81 and extract[4:] == (axis,)
            base = extract[3]
            add = defs.get(base)
            offset = 0
            if add and add[0] == 128:
                delta = defs[add[4]]
                assert delta[0] == 44
                const = defs[delta[3 + axis]]
                assert const[0] == 43 and len(const) == 4
                base, offset = add[3], const[3]
            key = (block[ref],hi[1],hi[3:6],lo[1],lo[3:5],lo[6],base,axis,offset)
            shared = axes.setdefault(key,ref)
            parts.append(shared)
            if shared != ref:
                candidates.update((ref,lo[2],extract[2]))
                if add and add[0] == 128:
                    candidates.add(add[2])
        coords[coord[2]] = (*coord[:3],*parts)
    if len(axes) != 8 or len(coords) != 16:
        raise ValueError('unexpected history clamp topology')
    out = [coords.get(x[2],x) if x[0] == 80 else x for x in r]
    # Count even literal operands and decorations as uses. Only remove
    # dead, side-effect-free definitions. Never rewrite arbitrary ID words.
    from collections import Counter
    uses = Counter(a for x in out for a in x[1:])
    keep = []
    for x in reversed(out):
        if x[0] in (12,81,128) and x[2] in candidates and uses[x[2]] == 1:
            uses.subtract(x[1:])
        else:
            keep.append(x)
    out = keep[::-1]
    pos = {x[2]:i for i,x in enumerate(out) if x[0] in (12,80)}
    for c in coords.values():
        assert all(pos[v] < pos[c[2]] and block[v] == block[c[2]] for v in c[3:])
    return (*w[:5], *(a for x in out for a in (len(x)<<16 | x[0], *x[1:])))


def transform(w):
    if len(w) == 28059:
        return shading_change(w), 4
    r = list(decode(w))
    header = list(w[:5])
    if len(w)>3000:
        r,_ = accumulate(r)
        mode = 1 if sum(x[0]==88 for x in r)>3 else 2
    else:
        r,header[3] = prepare(r,w[3])
        mode = 3
    return tuple(header+[a for x in r for a in (len(x)<<16|x[0],*x[1:])]),mode


def generate(data,validate):
    shaders = modules(data)
    # Fail closed on SDK/compiler drift, before interpreting any IDs.
    if bytes.fromhex(SPD_HASH) not in shaders or hashlib.sha256(b''.join(sorted(set(shaders) - {bytes.fromhex(SPD_HASH)}))).hexdigest() != 'fdc396c42eaf84bfa031e67c5058d53a831d7e8abb9e367f08fb2df851c7797f':
        raise ValueError('unrecognized FSR SDK shader set')
    chunks,rows = {},[]
    def add(old,new,mode):
        validate(pack(new))
        begin = next(i for i in range(5,len(old)) if old[i]!=new[i])
        tail = next(i for i in range(1,len(old)) if old[-i]!=new[-i])-1
        chunk = new[begin:len(new)-tail]
        assert old[:3]+(new[3],)+old[4:begin]+chunk+old[len(old)-tail:] == new
        index = chunks.setdefault(chunk,len(chunks))
        rows.append(f'{{{signature(old)}ULL,{len(old)},{new[3]},{begin},{tail},delta{index},{len(chunk)},{mode}}},')
    for digest in sorted(shaders):
        old = unpack(shaders[digest])
        new, mode = transform(old)
        if mode in (1,2):
            add(old,axis126(old),5)
        add(old,new,mode)
    lines = ['#define GOW113_READY 1']
    for words,i in chunks.items():
        lines.append(f'inline constexpr uint32_t delta{i}[] = {{')
        for j in range(0,len(words),20):
            lines.append(','.join(map(str,words[j:j+20]))+',')
        lines.append('};')
    return '\n'.join(lines+['inline constexpr Patch patches[] = {',*rows,'};',''])


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as folder:
        path = Path(folder)/'fsr.spv'
        def validate(blob):
            path.write_bytes(blob)
            subprocess.run([sys.argv[3],'--target-env','vulkan1.3','--scalar-block-layout',str(path)],check=True)
        Path(sys.argv[2]).write_text(generate(Path(sys.argv[1]).read_bytes(),validate))
        print('GOW113 FSR validated SDK variants')
