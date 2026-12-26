"""Match functions between the disc and title-update 360 executables.

Usage: python tools/research/x360diff.py DISC.pe TU.pe OUT.json

Function bounds come from .pdata.  Each function is hashed with address-dependent
bits masked (branch displacements to outside the function, 16-bit immediates of
lis/addi/ori/loads/stores), giving a "shape" hash; an exact hash (masking only
outside branches) separates changed bodies.  Unique shape matches are then
extended by call-graph neighbours.  OUT.json lists TU functions as
same / changed (shape same, constants differ) / new, with their disc twin.
"""
import json, struct, sys, collections
import pefile


def funcs(path):
    # tools/research/xex.py writes the loaded image: file offset == RVA
    img = open(path, "rb").read()
    p = pefile.PE(data=img, fast_load=True)
    base = p.OPTIONAL_HEADER.ImageBase
    pd = [s for s in p.sections if s.Name.rstrip(b"\0") == b".pdata"][0]
    raw = img[pd.VirtualAddress: pd.VirtualAddress + pd.Misc_VirtualSize]
    out = []
    for i in range(0, len(raw) - 7, 8):
        begin, packed = struct.unpack_from(">II", raw, i)
        if not begin:
            continue
        n = (packed >> 8) & 0x3FFFFF
        rva = begin - base
        code = struct.unpack_from(f">{n}I", img, rva)
        out.append((begin, code))
    return out


DFORM = set(range(7, 16)) | set(range(24, 30)) | set(range(32, 56)) | {58, 62}


def norm(addr, code, shape):
    end = addr + 4 * len(code)
    res = []
    calls = []
    for k, w in enumerate(code):
        op = w >> 26
        pc = addr + 4 * k
        if op == 18:  # b/bl
            d = w & 0x3FFFFFC
            if d & 0x2000000:
                d -= 0x4000000
            t = d if w & 2 else pc + d
            if not (addr <= t < end):
                if w & 1:
                    calls.append(t)
                w &= 0xFC000003
        elif op == 16:  # bc
            d = w & 0xFFFC
            if d & 0x8000:
                d -= 0x10000
            t = pc + d
            if not (addr <= t < end):
                w &= 0xFFFF0003
        elif shape and op in DFORM:
            w &= 0xFFFF0000
        res.append(w)
    return hash(tuple(res)), calls


def main():
    a, b, out = sys.argv[1:4]
    fa, fb = funcs(a), funcs(b)
    ha = {}
    for addr, code in fa:
        ha[addr] = (norm(addr, code, False)[0], *norm(addr, code, True))
    hb = {}
    for addr, code in fb:
        hb[addr] = (norm(addr, code, False)[0], *norm(addr, code, True))
    size_b = {addr: 4 * len(c) for addr, c in fb}
    match = {}
    kind = {}
    for idx, label in ((0, "same"), (1, "changed")):
        ia = collections.defaultdict(list)
        for x, h in ha.items():
            ia[h[idx]].append(x)
        ib = collections.defaultdict(list)
        for x, h in hb.items():
            if x not in match:
                ib[h[idx]].append(x)
        used = set(match.values())
        for h, xs in ib.items():
            ys = [y for y in ia.get(h, []) if y not in used]
            if len(xs) == 1 and len(ys) == 1:
                match[xs[0]] = ys[0]
                kind[xs[0]] = label
    # propagate along call lists of matched pairs (same position in call list)
    changed = True
    while changed:
        changed = False
        used = set(match.values())
        for x, y in list(match.items()):
            cb, ca = hb[x][2], ha[y][2]
            if len(cb) != len(ca):
                continue
            for tb, ta in zip(cb, ca):
                if tb in hb and tb not in match and ta in ha and ta not in used:
                    match[tb] = ta
                    used.add(ta)
                    kind[tb] = "same" if hb[tb][0] == ha[ta][0] else ("changed" if hb[tb][1] == ha[ta][1] else "modified")
                    changed = True
    # gap fill: functions keep their relative order; align unmatched runs between
    # monotonic anchors with an LCS on the shape hash, then pair leftovers 1:1
    import difflib
    for _ in range(3):
        xs = sorted(hb)
        ya = sorted(ha)
        pos_a = {y: i for i, y in enumerate(ya)}
        used = set(match.values())
        anchors = [(i, pos_a[match[x]]) for i, x in enumerate(xs) if x in match]
        for (i0, j0), (i1, j1) in zip(anchors, anchors[1:]):
            if j1 <= j0 or i1 - i0 < 2:
                continue
            gb = [x for x in xs[i0 + 1:i1] if x not in match]
            ga = [y for y in ya[j0 + 1:j1] if y not in used]
            if not gb or not ga:
                continue
            sm = difflib.SequenceMatcher(None, [hb[x][1] for x in gb], [ha[y][1] for y in ga], autojunk=False)
            for op, b0, b1, a0, a1 in sm.get_opcodes():
                if op == "equal" or (op == "replace" and b1 - b0 == a1 - a0):
                    for x, y in zip(gb[b0:b1], ga[a0:a1]):
                        match[x] = y
                        used.add(y)
                        kind[x] = "same" if hb[x][0] == ha[y][0] else ("changed" if hb[x][1] == ha[y][1] else "modified")
    res = []
    for x in sorted(hb):
        k = kind.get(x, "new")
        res.append({"tu": hex(x), "disc": hex(match[x]) if x in match else None, "kind": k, "size": size_b[x]})
    c = collections.Counter(r["kind"] for r in res)
    sz = collections.Counter()
    for r in res:
        sz[r["kind"]] += r["size"]
    print(dict(c), {k: v // 1024 for k, v in sz.items()}, "KiB")
    json.dump(res, open(out, "w"), indent=0)


if __name__ == "__main__":
    main()
