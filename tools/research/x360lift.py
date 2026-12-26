"""Compact pseudo-code of 360 functions (volatile registers folded into expressions; much shorter than x360dis.py).
python tools/research/x360lift.py [--disc] ADDR [ADDR...]     u32/u16/u8/f32(x) = memory; `loaded(h)` = handle has an object."""
import json, os, re, struct, sys
import capstone
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from x360xref import Img, BASE
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
MD = capstone.Cs(capstone.CS_ARCH_PPC, capstone.CS_MODE_64 | capstone.CS_MODE_BIG_ENDIAN)
MD.skipdata = True
LD = {"lwz": "u32", "lbz": "u8", "lhz": "u16", "lha": "s16", "lfs": "f32", "lfd": "f64", "ld": "u64", "lwa": "s32"}
ST = {"stw": "u32", "stb": "u8", "sth": "u16", "stfs": "f32", "stfd": "f64", "std": "u64"}
BIN = {"add": "+", "mullw": "*", "and": "&", "or": "|", "xor": "^", "divw": "/", "divwu": "/", "fadds": "+", "fadd": "+", "fsubs": "-",
       "fsub": "-", "fmuls": "*", "fmul": "*", "fdivs": "/", "fdiv": "/", "slw": "<<", "srw": ">>", "sraw": ">>", "mulld": "*"}
CC = {"eq": "==", "ne": "!=", "lt": "<", "gt": ">", "le": "<=", "ge": ">="}
VOL = {"r0", "r3", "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "ctr"} | {"f%d" % i for i in range(14)}


class Lift:
    def __init__(s, img):
        s.im = img; s.R = {}; s.out = []; s.crs = {}
    def g(s, r): return s.R.get(r, r)
    def num(s, e):
        try: return int(e, 0)
        except (ValueError, TypeError): return None
    def off(s, e, d):
        n = s.num(e)
        if n is not None: return "%#x" % ((n + d) & 0xffffffff)
        m = re.fullmatch(r"\((.*)\+(0x[0-9a-f]+)\)", e)
        if m and m.group(1).count("(") == m.group(1).count(")"): e = m.group(1); d += int(m.group(2), 16)
        return "(%s+%#x)" % (e, d) if d > 0 else "(%s-%#x)" % (e, -d) if d < 0 else e
    def mem(s, t, a):
        n = s.num(a)
        if t == "f32" and n and 0x82000000 <= n < 0x82150000: return "%g" % struct.unpack_from(">f", s.im.d, n - BASE)[0]
        if t == "f64" and n and 0x82000000 <= n < 0x82150000: return "%g" % struct.unpack_from(">d", s.im.d, n - BASE)[0]
        return "%s%s" % (t, a if a.startswith("(") and a.endswith(")") else "(%s)" % a)
    def set(s, r, e):
        if len(e) > 110 and r in VOL or r not in VOL: s.out.append("  %s = %s" % (r, e)); s.R[r] = r
        else: s.R[r] = e
        if r not in VOL and (s.num(e) is not None): s.R[r] = e; s.out.pop()
    def run(s, f):
        n = [l for b, l in s.im.funcs if b == f][0]
        ins = list(MD.disasm(s.im.d[f - BASE:f - BASE + n], f))
        lab = set()
        for i in ins:
            if i.mnemonic.startswith("b") and i.op_str:
                m = re.search(r"0x([0-9a-f]+)$", i.op_str)
                if m and not i.mnemonic.startswith("bl") or (m and i.mnemonic[:3] in ("blt", "ble")):
                    t = int(m.group(1), 16) & 0xffffffff
                    if f <= t < f + n: lab.add(t)
        s.out = ["func %x size %d" % (f, n)]
        const = {}
        for i in ins:
            m, o = i.mnemonic.rstrip("+-"), [x.strip() for x in re.split(r",", i.op_str)] if i.op_str else []
            if i.address in lab:
                if s.out[-1].startswith(("  goto", "  return")): s.R = {r: e for r, e in s.R.items() if r not in VOL}
                for r, e in list(s.R.items()):
                    if r in VOL and e != r and s.live(ins, i.address, r): s.out.append("  %s = %s" % (r, e))
                s.R = {r: e for r, e in s.R.items() if r not in VOL}
                s.out.append("L%x:" % (i.address & 0xffffff))
            dot = m.endswith("."); m = m.rstrip(".")
            if m in ("mflr", "nop", "mtlr", "stwu", "stdu", "ori") and (m != "ori" or o[0] == o[1] == "r0"): continue
            if m == "bl":
                t = int(i.op_str, 16) & 0xffffffff
                if 0x82ac4800 <= t < 0x82ac4960: continue
                s.call("%x" % t); continue
            if m in ("bctrl",): s.call("(*%s)" % s.g("ctr")); continue
            if m in ("lfd", "ld", "addi") and o[0] in ("r1", "f31", "f30", "f29", "f28", "r31", "r30", "r29") and "r1" in i.op_str[3:] and i.address > f + n - 32: continue
            if m == "bctr": s.out.append("  goto *%s" % s.g("ctr")); continue
            if m == "mtctr": s.R["ctr"] = s.g(o[0]); continue
            if m == "blr": s.out.append("  return r3=%s" % s.g("r3")); continue
            if m == "b":
                t = int(i.op_str, 16) & 0xffffffff
                if 0x82ac4800 <= t < 0x82ac4960 or not f <= t < f + n:
                    if not f <= t < f + n and not 0x82ac4800 <= t < 0x82ac4960: s.call("tail %x" % t)
                    s.out.append("  return r3=%s f1=%s" % (s.g("r3"), s.g("f1")))
                else:
                    for r, e in list(s.R.items()):
                        if r in VOL and e != r and s.live(ins, t, r): s.out.append("  %s = %s" % (r, e))
                    s.out.append("  goto L%x" % (t & 0xffffff))
                continue
            if m[0] == "b" and m[1:3] in CC or m in ("bdnz", "bdz", "bso", "bns"):
                cr = o[0] if len(o) > 1 else "cr0"; t = o[-1]
                l = "return" if m.endswith("lr") else "goto L%x" % (int(t, 16) & 0xffffff)
                if not m.endswith("lr"):
                    for r, e in list(s.R.items()):
                        if r in VOL and e != r and not re.fullmatch(r"0x[0-9a-f]+", e) and s.live(ins, int(t, 16) & 0xffffffff, r):
                            s.out.append("  %s = %s" % (r, e)); s.R[r] = r
                        elif r in VOL and e != r and s.live(ins, int(t, 16) & 0xffffffff, r): s.out.append("  %s = %s" % (r, e))
                a, b = s.crs.get(cr if cr.startswith("cr") else "cr0", ("?", "?"))
                s.out.append("  if (%s %s %s) %s" % (a, CC.get(m[1:3], m), b, l)); continue
            if m[:3] in ("cmp", "fcm"):
                if len(o) == 2: o = ["cr0"] + o
                b = s.g(o[2]) if o[2][0] in "rf" else o[2]
                s.crs[o[0]] = (s.g(o[1]), b); continue
            if m in LD or m in ST or m.rstrip("x") in LD or m.rstrip("x") in ST:
                if m in LD or m in ST:
                    x = re.fullmatch(r"(-?\w+)\((\w+)\)", o[1]); a = s.off("0" if x.group(2) in ("0",) else s.g(x.group(2)), int(x.group(1), 0))
                    k = m
                else: k = m[:-1]; a = "(%s+%s)" % (s.g(o[1]) if o[1] not in ("0", "r0") else "0", s.g(o[2]))
                if k in LD: s.set(o[0], s.mem(LD[k], a))
                elif m != "std" or not a.startswith("(r1"): s.out.append("  %s = %s" % (s.mem(ST[k], a), s.g(o[0])))
                continue
            if m in ("li",): s.set(o[0], "%#x" % (int(o[1], 0) & 0xffffffff))
            elif m == "lis": s.set(o[0], "%#x" % ((int(o[1], 0) << 16) & 0xffffffff))
            elif m == "addi": s.set(o[0], s.off(s.g(o[1]), int(o[2], 0)))
            elif m == "slwi": s.set(o[0], "(%s<<%s)" % (s.g(o[1]), o[2]))
            elif m in ("mr", "fmr", "frsp", "extsw", "fcfid"): s.set(o[0], s.g(o[1]))
            elif m == "clrlwi": s.set(o[0], "(%s&%#x)" % (s.g(o[1]), 0xffffffff >> int(o[2], 0)))
            elif m == "clrldi": s.set(o[0], s.g(o[1]))
            elif m == "rlwinm":
                sh, mb, me = (int(x, 0) for x in o[2:5]); v = s.g(o[1])
                h = re.fullmatch(r"u32\((.*)\+0x8\)", v)
                if (sh, mb, me) == (4, 31, 31) and h: s.set(o[0], "loaded(%s)" % h.group(1))
                elif me == 31 and mb: s.set(o[0], "((%s>>%d)&%#x)" % (v, (32 - sh) % 32, 0xffffffff >> mb))
                elif mb == 0 and me == 31 - sh: s.set(o[0], "(%s<<%d)" % (v, sh))
                else: s.set(o[0], "rlw(%s,%d,%d,%d)" % (v, sh, mb, me))
            elif m in BIN: s.set(o[0], "(%s%s%s)" % (s.g(o[1]), BIN[m], s.g(o[2])))
            elif m == "subf": s.set(o[0], "(%s-%s)" % (s.g(o[2]), s.g(o[1])))
            elif m in ("fmadds", "fmadd"): s.set(o[0], "(%s*%s+%s)" % (s.g(o[1]), s.g(o[2]), s.g(o[3])))
            else:
                rd = o[0] if o else ""
                e = "%s(%s)" % (m, ",".join(s.g(x) for x in o[1:]))
                if re.fullmatch(r"[rf]\d+", rd) and not m.startswith("st"): s.set(rd, e)
                else: s.out.append("  %s %s" % (m, ",".join(s.g(x) for x in o)))
            if dot: s.crs["cr0"] = (s.g(o[0]), "0")
        return "\n".join(s.out)
    def live(s, ins, t, r):
        """is r read before being written, scanning straight on from t"""
        for i in ins:
            if i.address < t: continue
            if i.mnemonic == "bl" or i.mnemonic == "bctrl": return r in ("r3", "r4", "r5", "r6")
            o = [x.strip() for x in i.op_str.split(",")]
            m = i.mnemonic
            w = not (m.startswith(("st", "cmp", "fcmp", "b", "mtctr")))
            if r in re.findall(r"\b[rf]\d+\b", ",".join(o[1:] if w else o)): return True
            if w and o and o[0] == r: return False
            if m in ("blr", "b"): return r == "r3"
        return False
    def call(s, t):
        a = []
        for k in range(3, 11):
            r = "r%d" % k
            if r in s.R and s.R[r] is not None: a.append(s.R[r])
            else: break
        fl = [s.R["f%d" % k] for k in range(1, 5) if "f%d" % k in s.R and s.R["f%d" % k] != "f%d" % k]
        s.n = getattr(s, "n", 0) + 1
        s.out.append("  v%d = %s(%s)" % (s.n, t, ", ".join(a + fl)))
        s.R = {r: e for r, e in s.R.items() if r not in VOL}; s.R["r3"] = "v%d" % s.n; s.R["f1"] = "fv%d" % s.n


if __name__ == "__main__":
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    im = Img(os.path.join(ROOT, "out", "x360", "disc.pe" if "--disc" in sys.argv else "tu.pe"))
    for x in a:
        f = im.func_of(int(x, 16))
        if not f: print("func %s: leaf without pdata, use x360dis" % x); continue
        l = Lift(im); l.R = {"r%d" % k: "a%d" % (k - 2) for k in range(3, 9)}
        # incoming args: only used where read, so calls in the entry block may list too many
        print(l.run(f)); print()
