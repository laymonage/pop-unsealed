"""Attribute new/modified TU functions to new classes via vtables.
python tools/research/x360vt.py  (uses out/x360/{tu.pe,classes_tu.json,classes_disc.json,fdiff.json})"""
import json, struct, sys, collections
sys.path.insert(0, "tools/research")
from x360xref import Img, BASE
im = Img("out/x360/tu.pe")
fd = {int(f["tu"], 16): f for f in json.load(open("out/x360/fdiff.json"))}
starts = set(fd)
ct = json.load(open("out/x360/classes_tu.json")); cd = json.load(open("out/x360/classes_disc.json"))
def is_vt(a):
    try: return all(im.u32(a + 4 * i) in starts for i in range(3))
    except Exception: return False
def vt_len(a):
    n = 0
    while im.u32(a + 4 * n) in starts: n += 1
    return n
def addrs_and_calls(f):
    fl = fd[f]["size"]; hi = {}; A = set(); C = set()
    for a in range(f, f + fl, 4):
        w = im.u32(a); op = w >> 26; rd = (w >> 21) & 31; ra = (w >> 16) & 31; imm = w & 0xFFFF
        if op == 15 and ra == 0: hi[rd] = imm << 16
        elif op == 14 and ra in hi: A.add((hi[ra] + (imm - 0x10000 if imm & 0x8000 else imm)) & 0xFFFFFFFF)
        elif op == 18 and w & 1:
            dd = w & 0x3FFFFFC
            if dd & 0x2000000: dd -= 0x4000000
            C.add((a + dd) & 0xFFFFFFFF)
    return A, C
callees = {}
def cg(f):
    if f not in callees: callees[f] = addrs_and_calls(f)
    return callees[f]
out = {}
for name, c in ct.items():
    if not c["create"] or c["size"] >= 0x100000: continue
    newcls = name not in cd
    if not newcls and cd[name]["size"] == c["size"]: continue
    seen = set(); frontier = [int(c["create"], 16)]; vts = set()
    for depth in range(3):
        nxt = []
        for f in frontier:
            if f in seen or f not in fd: continue
            seen.add(f); A, C = cg(f)
            vts |= {a for a in A if is_vt(a)}
            nxt += list(C)
        frontier = nxt
    meth = set()
    for v in vts: meth |= {im.u32(v + 4 * i) for i in range(vt_len(v))}
    k = collections.Counter(fd[m]["kind"] for m in meth)
    out[name] = {"new_class": newcls, "vtables": [hex(v) for v in sorted(vts)], "methods": {hex(m): fd[m]["kind"] for m in sorted(meth)}}
    print(f"{name:40s} {'NEW' if newcls else 'resized'} vt={len(vts)} new={k['new']} mod={k['modified']}")
json.dump(out, open("out/x360/class_methods.json", "w"), indent=0)
