"""Enumerate static ClassDesc records in a 360 image: desc+32 name, +36 parent id, +40 class id (CRC32 name), +44 size, +104 create.
python tools/research/x360classes.py IMAGE.pe OUT.json  -> {name: {desc, id, parent, size, create, vtables}}
vtables: addresses stored (lis/addi + stw at offset 0) by the create function and its first-level callees."""
import json, re, struct, sys, zlib
sys.path.insert(0, __file__.rsplit("\\", 1)[0].rsplit("/", 1)[0])
from x360xref import Img, BASE
def main(path, out):
    im = Img(path); d = im.d
    text = [(a, a + l) for a, l in im.funcs]
    lo, hi = text[0][0], text[-1][1]
    res = {}
    for o in range(0, len(d) - 140, 4):
        nm, parent, cid, size = struct.unpack_from(">IIII", d, o)
        if not (BASE <= nm < BASE + len(d)) or not cid: continue
        r = nm - BASE
        m = re.match(rb"[A-Za-z_][A-Za-z0-9_:<>]{1,80}\0", d[r:r + 90])
        if not m: continue
        name = m.group()[:-1]
        if zlib.crc32(name) != cid: continue
        desc = BASE + o - 32
        create = struct.unpack_from(">I", d, o + 72)[0]
        res[name.decode()] = dict(desc=hex(desc), id=hex(cid), parent=hex(parent), size=size,
                                  create=hex(create) if lo <= create < hi else None)
    json.dump(res, open(out, "w"), indent=0)
    print(len(res), "classes,", sum(1 for v in res.values() if v["create"]), "with create fn")
if __name__ == "__main__":
    main(*sys.argv[1:3])
