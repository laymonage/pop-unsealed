"""Pairs every function of the 360 title update with its disc twin and says exactly what differs; the basis of tu_account.py.

Stricter than x360diff.py: addresses are resolved, so that called functions, texts, constants in .rdata and global variables are compared by what they
are, not masked. Also covers small functions without .pdata. Result (pickle): list of dicts tu, size, pdata, disc, diff
  diff = None (no twin) or a list of (kind, tu address, tu value, disc value); empty = the same code
  kinds: shape (other instructions), imm, id (32-bit constant, mostly a class id), off (field offset), str, const, data (global variable), call, stack
python tools/research/x360match.py        (reads out/x360/{disc.pe,tu.pe,fdiff.json}, writes out/x360/match.pkl)"""
import bisect, collections, difflib, json, os, pickle, struct, sys
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "research"))
from x360xref import BASE, Img

X = os.path.join(ROOT, "out", "x360")
LAYOUT = {"disc.pe": (0x82140000, 0x82C98114, 0x82CA0000, 0x82E60000), "tu.pe": (0x82150000, 0x82CD6314, 0x82CE0000, 0x82EA0000)}
LOADS = set(range(32, 56)) | {58, 62}
IMMS = {7, 8, 10, 11, 12, 13, 14, 15, 24, 25, 26, 27, 28, 29}


def sext(v, bits):
    return v - (1 << bits) if v >> (bits - 1) else v


class Side:
    def __init__(s, name):
        s.im = Img(os.path.join(X, name))
        s.t0, s.t1, s.d0, s.d1 = LAYOUT[name]
        s.pd = dict(s.im.funcs)
        s.size = {a: n for a, n in s.im.funcs if n}
        s.leaves()
        s.starts = sorted(s.size)
        s.raw = {}
        s.tok = {a: s.tokens(a) for a in s.starts}

    def leaves(s):
        """functions without .pdata: the gaps between the others, cut behind each blr/b that no branch jumps over"""
        ends = [(a, a + n) for a, n in sorted(s.size.items())]
        gaps = [(e, b) for (_, e), (b, _) in zip(ends, ends[1:]) if b > e] + [(ends[-1][1], s.t1)]
        for lo, hi in gaps:
            a = lo
            while a < hi:
                if s.im.u32(a) == 0 or s.im.u32(a) == 0x60000000:
                    a += 4
                    continue
                if s.t0 <= s.im.u32(a) < s.t1 and BASE < s.im.u32(a + 4) < s.t0:  # exception handler and its data
                    a += 8
                    continue
                st = a
                far = a
                while a < hi:
                    w = s.im.u32(a)
                    op = w >> 26
                    if op == 16:
                        far = max(far, a + sext(w & 0xFFFC, 16))
                    stop = w in (0x4E800020, 0x4E800420) or op == 18 and not w & 1
                    a += 4
                    if w == 0x4E800420:  # a jump table may follow
                        while a < hi and st <= s.im.u32(a) < st + 0x4000:
                            far = max(far, s.im.u32(a))
                            a += 4
                    if stop and a > far:
                        break
                if a - st >= 4:
                    s.size[st] = a - st

    def text(s, a):
        return s.t0 <= a < s.t1

    def cstr(s, a):
        e = s.im.d.find(b"\0", a - BASE, a - BASE + 200)
        b = s.im.d[a - BASE:e] if e >= 0 else b""
        return b.decode("ascii") if len(b) >= 3 and all(32 <= c < 127 or c in (9, 10, 13) for c in b) else None

    def tokens(s, f):
        end = f + s.size[f]
        hi, out = {}, []
        for i, a in enumerate(range(f, end, 4)):
            w = s.im.u32(a)
            if f <= w < end and w & 3 == 0:  # jump table
                out.append((0, "", w - f))
                continue
            op, rd, ra, imm = w >> 26, w >> 21 & 31, w >> 16 & 31, w & 0xFFFF
            if op == 18:
                t = (sext(w & 0x3FFFFFC, 26) + (0 if w & 2 else a)) & 0xFFFFFFFF
                out.append((w, "", 0) if f <= t < end else (w & 0xFC000003, "call", t))
            elif op == 16:
                t = a + sext(w & 0xFFFC, 16)
                out.append((w, "", 0) if f <= t < end else (w & 0xFFFF0003, "call", t))
            elif op == 15 and ra == 0:
                out.append((w & 0xFFFF0000, "imm", imm))
                hi[rd] = (imm << 16, i)
            elif op in LOADS or op in IMMS:
                sx = sext(imm & 0xFFFC if op in (58, 62) else imm, 16)
                low = w & 3 if op in (58, 62) else 0
                src = ra
                if src in hi and op != 7 and op != 8 and op not in (10, 11):
                    base, at = hi[src]
                    v = (base | imm if op in (24, 25) else base + sx) & 0xFFFFFFFF
                    if op != 24 and op != 25 and BASE <= v < s.d1:
                        if out[at][1] == "imm":
                            out[at] = (out[at][0], "", 0)
                        s.raw[a] = v
                        if s.text(v):
                            out.append((w & 0xFFFF0000 | low, "fn", v))
                        elif v < s.d0:
                            n = 8 if op == 50 or op == 58 else 4 if op in LOADS else 0
                            t = None if n else s.cstr(v)
                            out.append((w & 0xFFFF0000 | low, "const", s.im.d[v - BASE:v - BASE + n]) if n else
                                       (w & 0xFFFF0000 | low, "str", t) if t else (w & 0xFFFF0000 | low, "data", v))
                        else:
                            t = s.cstr(v) if op == 14 else None
                            out.append((w & 0xFFFF0000 | low, "data", v))
                    elif op == 24 and out[at][1] == "imm":  # lis+ori: one constant, mostly a class id
                        out[at] = (out[at][0], "", 0)
                        out.append((w & 0xFFFF0000, "id", v))
                    else:
                        out.append((w & 0xFFFF0000 | low, "imm", imm))
                elif op in LOADS or op == 14 and ra not in (0, 1):
                    out.append((w & 0xFFFF0000 | low, "stack" if ra == 1 else "off", sx))
                elif ra == 1:
                    out.append((w & 0xFFFF0000 | low, "stack", sx))
                else:
                    out.append((w & 0xFFFF0000 | low, "imm", sx))
                if op in range(32, 36) or op in range(40, 44) or op in (7, 8, 12, 13, 14, 15, 58):
                    hi.pop(rd, None)
                elif op in range(24, 30):
                    hi.pop(ra, None)
            else:
                out.append((w, "", 0))
        return out


def vtables(S):
    """tables of functions in .rdata whose start some code refers to: {address: [functions]}"""
    refs, out = set(S.raw.values()), {}
    for a in sorted(refs):
        n = 0
        while BASE + 0x400 <= a < S.t0 and a % 4 == 0 and S.im.u32(a + 4 * n) in S.size and (n == 0 or a + 4 * n not in refs) and n < 400:
            n += 1
        if n >= 2:
            out[a] = [S.im.u32(a + 4 * i) for i in range(n)]
    return out


def pair_vtables(A, B, VA, VB, match):
    """{TU table: disc table}, by the functions they share"""
    for S in (A, B):
        if not hasattr(S, "body"):
            S.body = {f: hash(tuple((t[0], t[2] if t[1] != "call" else 0) for t in S.tok[f])) if n <= 24 else f for f, n in S.size.items()}
    eq = lambda x, y: match.get(x) == y or B.body[x] == A.body[y]
    idx = collections.defaultdict(set)
    for v, s in VA.items():
        for i, f in enumerate(s):
            if A.size[f] > 24:
                idx[i, f].add(v)
    vp = {}
    for v, s in VB.items():
        c = set()
        for i, x in enumerate(s):
            for j in range(-3, 4):
                c |= idx.get((i + j, match.get(x)), set()) if B.size[x] > 24 else set()
        if c:
            vp[v] = max(sorted(c), key=lambda w: sum(eq(a, b) for a, b in zip(s, VA[w])) - abs(len(s) - len(VA[w])))
    return vp


def main():
    A, B = Side("disc.pe"), Side("tu.pe")
    fd = json.load(open(os.path.join(X, "fdiff.json")))
    match = {int(f["tu"], 16): int(f["disc"], 16) for f in fd if f["disc"]}
    shape = {}
    loose = {}
    for S in (A, B):
        for f, t in S.tok.items():
            shape[S, f] = hash(tuple(x[0] for x in t))
            loose[S, f] = hash(tuple((x[0], x[2] if x[1] in ("imm", "id", "str", "const") else x[1]) for x in t))
    for S in (A, B):  # two rounds over the called functions
        for _ in range(2):
            new = {f: hash((loose[S, f], tuple(loose.get((S, x[2]), 0) for x in t if x[1] in ("call", "fn")))) for f, t in S.tok.items()}
            for f, h in new.items():
                loose[S, f] = h
    by = collections.defaultdict(list)
    for f in A.tok:
        by[shape[A, f]].append(f)

    # global variables and tables: which disc address belongs to which TU address, by votes
    def votes():
        v = collections.defaultdict(collections.Counter)
        cv.clear()
        for x, y in match.items():
            if y in A.tok and x in B.tok and shape[A, y] == shape[B, x]:
                for p, q in zip(B.tok[x], A.tok[y]):
                    if p[1] == q[1] == "data":
                        v[p[2]][q[2]] += 1
                    elif p[1] == q[1] == "call":
                        cv[p[2]][q[2]] += 1
        dcheck.clear()
        return {k: c.most_common(1)[0][0] for k, c in v.items()}, v

    cv = collections.defaultdict(collections.Counter)  # votes for the targets of calls: also entries in the middle of a function (register saving)
    dcheck = {}

    def fnok(p, q):
        return p == q or callok(p, q)

    def dataok(p, q):
        """same variable or table: the usual partner, and either seen in more than one function or with the same content"""
        if dmap.get(p) != q:
            return False
        if dvotes[p][q] > 1:
            return True
        if (p, q) not in dcheck and p >= B.d0:  # a variable: between the neighbours of its partner
            i = bisect.bisect_left(dkeys, p)
            lo = [dmap[k] for k in dkeys[max(i - 4, 0):i]]
            up = [dmap[k] for k in dkeys[i + 1:i + 5]]
            dcheck[p, q] = sum(k < q for k in lo) >= len(lo) / 2 and sum(k > q for k in up) >= len(up) / 2
        if (p, q) not in dcheck:
            ok = True
            for i in range(0, 256, 4):
                if i and (p + i in dmap or p + i >= B.d1 or q + i >= A.d1):
                    break
                u, w = B.im.u32(p + i & ~3), A.im.u32(q + i & ~3)
                if u != w and not (B.text(u) and A.text(w) and fnok(u, w)) and not (BASE <= u < B.d1 and BASE <= w < A.d1 and not B.text(u) and not A.text(w)):
                    ok = False
                    break
            dcheck[p, q] = ok
        return dcheck[p, q]

    def callok(p, q):
        c = cv.get(p)
        if c and c[q] > 2 and c[q] > 0.8 * sum(c.values()):
            return True
        if p not in B.size and q not in A.size:  # into the middle of a function
            f, g = B.starts[bisect.bisect_right(B.starts, p) - 1], A.starts[bisect.bisect_right(A.starts, q) - 1]
            return p - f == q - g and match.get(f) == g
        return match.get(p) == q or (B, p) in loose and loose[B, p] == loose.get((A, q))

    def ptrok(u, w):
        """a constant that is a pointer"""
        if B.text(u) and A.text(w):
            return callok(u, w)
        return BASE < u < B.d1 and BASE < w < A.d1 and (u < B.d0) == (w < A.d0)

    def compare(x, y):
        r = []
        a = x
        for p, q in zip(B.tok[x], A.tok[y]):
            if p != q:
                off = a - x
                u, w = B.raw.get(a), A.raw.get(y + off)
                if u and w and u != w and (u ^ w) & 0xFFFF == 0 and p[0] == q[0]:
                    pass  # not an address: a structure offset next to a stale upper half
                elif p[0] != q[0]:
                    r.append(("shape", a, p[0], q[0]))
                elif p[1] != q[1]:
                    r.append(("shape", a, p[1:], q[1:]))
                elif p[1] == "data":
                    if not dataok(p[2], q[2]):
                        r.append(("data", a, p[2], q[2]))
                elif p[1] in ("call", "fn"):
                    if not callok(p[2], q[2]):
                        r.append(("call", a, p[2], q[2]))
                elif p[1] == "imm" and (p[2] - q[2]) & 0xFFFF in (0x3E, 0x3F, 0x40, 0x41, 0x10, 0xF) and p[2] & 0xFF00 == 0x8200:
                    pass  # upper half of an address that the simple tracking lost
                elif p[1] == "const" and len(p[2]) == 4 and ptrok(*struct.unpack(">II", p[2] + q[2])):
                    pass
                else:
                    r.append((p[1], a, p[2], q[2]))
            a += 4
        return r

    W = {"shape": 50, "imm": 10, "id": 10, "str": 20, "const": 10, "call": 5, "data": 3, "off": 1, "stack": 1}
    score = lambda d: sum(W[k[0]] for k in d)
    # the same slot of the same virtual table: the surest twin
    VA, VB = vtables(A), vtables(B)
    slot = {}
    for _ in range(3):
        vp = pair_vtables(A, B, VA, VB, match)
        used = collections.Counter(vp.values())
        sv = collections.defaultdict(collections.Counter)
        for v, w in vp.items():
            if used[w] == 1 and len(VB[v]) == len(VA[w]):
                for x, y in zip(VB[v], VA[w]):
                    sv[x][y] += 1
        n = 0
        for x, c in sv.items():
            y, k = c.most_common(1)[0]
            if k > 0.6 * sum(c.values()) and (match.get(x) not in c or c[match[x]] < k):
                n += match.get(x) != y
                match[x] = y
            if len(c) == 1:
                slot[x] = y
        print("vtables", len(VB), "paired", len(vp), "twins changed", n)
    # functions without a twin whose neighbours have one: small ones by order
    for rnd in range(4):
        dmap, dvotes = votes()
        dkeys = sorted(dmap)
        used = set(match.values())
        n = 0
        for x in B.starts:
            y = match.get(x)
            cur = score(compare(x, y)) if y in A.tok and shape[A, y] == shape[B, x] else None
            if cur == 0:
                continue
            c = by.get(shape[B, x], []) if x not in slot else []
            if not c or cur is not None and len(c) == 1:
                continue
            i = bisect.bisect_left(B.starts, x)
            near = next((match[B.starts[j]] for j in range(i - 1, max(i - 40, 0), -1) if B.starts[j] in match), x - 0x10000)
            if len(c) > 60:
                k = bisect.bisect_left(c, near)
                c = c[max(k - 30, 0):k + 30]
            best = min(c, key=lambda y: (score(compare(x, y)), y in used, abs(y - near)))
            s = score(compare(x, best))
            if cur is None and y is None or cur is not None and s < cur or cur is None and s < 10:
                match[x] = best
                n += 1
        print("round", rnd, "new pairs", n)
        if not n:
            break
    dmap, dvotes = votes()
    dkeys = sorted(dmap)
    res = []
    for x in B.starts:
        y = match.get(x)
        if y not in A.tok:
            y = None
        d = None
        if y is not None:
            d = compare(x, y) if shape[A, y] == shape[B, x] else [("shape", x, B.size[x], A.size[y])]
        res.append(dict(tu=x, size=B.size[x], pdata=x in B.pd, disc=y, diff=d))
    pickle.dump(dict(res=res, dmap=dmap, vt=VB, vtdisc=VA, vp=vp, slot=slot), open(os.path.join(X, "match.tmp"), "wb"))
    os.replace(os.path.join(X, "match.tmp"), os.path.join(X, "match.pkl"))
    fk = {int(f["tu"], 16): f["kind"] for f in fd}
    c = collections.Counter()
    for r in res:
        ks = "none" if r["diff"] is None else "+".join(sorted({k[0] for k in r["diff"]})) or "SAME"
        c[fk.get(r["tu"], "leaf"), ks] += 1
    for k, v in sorted(c.items(), key=lambda kv: (kv[0][0], -kv[1])):
        print(k, v)


if __name__ == "__main__":
    main()
