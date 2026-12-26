"""Per-function string references in a 360 image (lis/addi|ori|lwz pairs).
Usage: python tools/research/x360refs.py IMAGE.pe FDIFF.json OUT.json  (adds 'strs' to new/modified entries)"""
import json, re, struct, sys
img = open(sys.argv[1], "rb").read()
fd = json.load(open(sys.argv[2]))
BASE = 0x82000000
def cstr(a):
    r = a - BASE
    if not (0 <= r < len(img)):
        return None
    m = re.match(rb"[\x20-\x7e]{4,}", img[r:r + 200])
    return m.group().decode() if m and img[r + len(m.group())] == 0 else None
for f in fd:
    if f["kind"] not in ("new", "modified"):
        continue
    a = int(f["tu"], 16); n = f["size"] // 4
    code = struct.unpack_from(f">{n}I", img, a - BASE)
    hi = {}
    out = []
    for w in code:
        op = w >> 26; rd = (w >> 21) & 31; ra = (w >> 16) & 31; imm = w & 0xFFFF
        if op == 15 and ra == 0:
            hi[rd] = imm << 16
        elif op in (14, 32, 24) and ra in hi:
            s = imm - 0x10000 if (op != 24 and imm & 0x8000) else imm
            v = (hi[ra] + s) & 0xFFFFFFFF
            t = cstr(v)
            if t and t not in out:
                out.append(t)
    f["strs"] = out
json.dump(fd, open(sys.argv[3], "w"), indent=0)
