"""Xrefs in a 360 image (file offset == RVA, base 0x82000000).
python tools/research/x360xref.py IMAGE.pe ADDR|STRING ...   -> code refs (lis+addi/ori/load pairs, bl) and data pointer refs
Importable: load(img), func_of(addr), refs_to(targets)."""
import bisect, struct, sys
BASE = 0x82000000
class Img:
    def __init__(s, path):
        import pefile
        s.d = open(path, "rb").read()
        p = pefile.PE(data=s.d, fast_load=True)
        pd = [x for x in p.sections if x.Name.rstrip(b"\0") == b".pdata"][0]
        raw = s.d[pd.VirtualAddress:pd.VirtualAddress + pd.Misc_VirtualSize]
        s.funcs = []
        for i in range(0, len(raw) - 7, 8):
            b, pk = struct.unpack_from(">II", raw, i)
            if b:
                s.funcs.append((b, 4 * ((pk >> 8) & 0x3FFFFF)))
        s.funcs.sort()
        s.starts = [f[0] for f in s.funcs]
    def u32(s, a): return struct.unpack_from(">I", s.d, a - BASE)[0]
    def func_of(s, a):
        i = bisect.bisect_right(s.starts, a) - 1
        if i >= 0 and a < s.funcs[i][0] + s.funcs[i][1]:
            return s.funcs[i][0]
    def code_refs(s, targets):
        """yield (target, insn_addr) for lis/addi pairs and bl"""
        T = set(targets)
        for fa, fl in s.funcs:
            hi = {}
            for a in range(fa, fa + fl, 4):
                w = s.u32(a); op = w >> 26; rd = (w >> 21) & 31; ra = (w >> 16) & 31; imm = w & 0xFFFF
                if op == 15 and ra == 0:
                    hi[rd] = imm << 16; continue
                if op == 18 and (w & 1):
                    dd = w & 0x3FFFFFC
                    if dd & 0x2000000: dd -= 0x4000000
                    t = (a + dd) & 0xFFFFFFFF
                    if t in T: yield t, a
                    continue
                if ra in hi and op in (14, 24, 32, 34, 36, 40, 48, 50):
                    sx = imm - 0x10000 if (op != 24 and imm & 0x8000) else imm
                    v = (hi[ra] + sx) & 0xFFFFFFFF
                    if v in T: yield v, a
    def data_refs(s, targets):
        T = set(targets)
        for o in range(0, len(s.d) - 3, 4):
            v = struct.unpack_from(">I", s.d, o)[0]
            if v in T: yield v, BASE + o
    def find_str(s, txt):
        b = txt.encode() + b"\0"; out = []; i = s.d.find(b)
        while i >= 0:
            if i == 0 or s.d[i - 1] == 0: out.append(BASE + i)
            i = s.d.find(b, i + 1)
        return out
if __name__ == "__main__":
    im = Img(sys.argv[1])
    for q in sys.argv[2:]:
        ts = [int(q, 16)] if q.startswith("0x") else im.find_str(q)
        print(q, [hex(t) for t in ts])
        for t, a in im.code_refs(ts): print("  code", hex(a), "in", hex(im.func_of(a) or 0))
        for t, a in im.data_refs(ts): print("  data", hex(a))
