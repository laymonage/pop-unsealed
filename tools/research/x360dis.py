"""Disassemble a function of a 360 image with name hints (file offset == RVA, base 0x82000000).
python tools/research/x360dis.py IMAGE.pe ADDR [ADDR...]   whole function containing each ADDR; annotates lis+addi/lwz constants,
C strings, and class ids. --callers: list the bl callers of the function instead."""
import json, os, struct, sys
import capstone
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from x360xref import Img, BASE
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    img = Img(a[0])
    ids, creates = {}, {}
    try:
        for n, v in json.load(open(os.path.join(ROOT, "out", "x360", "classes_tu.json"))).items():
            ids[int(v["id"], 0)] = n; ids[int(v["desc"], 0)] = "desc " + n; creates[int(v["create"] or "0", 0)] = "create " + n
    except (OSError, ValueError, AttributeError):
        pass
    md = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_32 | capstone.CS_MODE_BIG_ENDIAN)
    md.skipdata = True

    def note(v):
        if v in ids: return ids[v]
        if v in creates: return creates[v]
        o = v - BASE
        if 0 <= o < len(img.d) - 4:
            s = img.d[o:o + 48].split(b"\0")[0]
            if len(s) >= 4 and all(32 <= c < 127 for c in s): return repr(s.decode())
        return ""
    for x in a[1:]:
        f = img.func_of(int(x, 16))
        leaf = 0
        if f is None:  # leaf without .pdata: disassemble to the first blr
            f = int(x, 16)
            while leaf < 0x400 and img.u32(f + leaf) not in (0x4E800020, 0x4E800420): leaf += 4
            leaf += 4
        if "--callers" in sys.argv:
            print("callers of %08x:" % f, " ".join("%08x(in %08x)" % (r, img.func_of(r)) for _, r in img.code_refs([f]))); continue
        n = leaf or dict(img.funcs)[f]
        print("func %08x size %d" % (f, n)); hi = {}
        for i in md.disasm(img.d[f - BASE:f - BASE + n], f):
            c = ""; p = [q.strip() for q in i.op_str.split(",")]
            try:
                if i.mnemonic == "lis": hi[p[0]] = (int(p[1], 0) & 0xFFFF) << 16
                elif i.mnemonic in ("addi", "ori") and p[1] in hi:
                    v = (hi[p[1]] + int(p[2], 0)) & 0xFFFFFFFF if i.mnemonic == "addi" else hi[p[1]] | int(p[2], 0)
                    c = "%08x %s" % (v, note(v)); hi.pop(p[0], None)
                elif "(" in i.op_str and p[-1].split("(")[1][:-1] in hi:
                    d, r = p[-1].split("("); c = "[%08x]" % ((hi[r[:-1]] + int(d or "0", 0)) & 0xFFFFFFFF)
                elif i.mnemonic == "bl": c = creates.get(int(p[0], 0), "")
            except (ValueError, IndexError): pass
            print("%08x  %-8s %s%s" % (i.address, i.mnemonic, i.op_str, "   ; " + c if c else ""))


main()
