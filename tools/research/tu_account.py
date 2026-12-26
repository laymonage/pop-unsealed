"""Accounts for the functions that the title update (TU) of the 360 game added or changed: writes data/tu_functions.tsv.

python tools/research/x360match.py                  first: pairs the functions with the disc's (out/x360/match.pkl)
python tools/research/tu_account.py                 updates the table: rules decide what they safely can, verdicts by hand (column "by") are kept
python tools/research/tu_account.py merge FILE...   takes verdicts by hand from files with the columns address, verdict, reason
python tools/research/tu_account.py show ADDR...    what the tool knows about a function

Rows: all functions of kind new and modified in fdiff.json, those of kind changed that are not simply the same code at another address, and functions
without .pdata ("leaf") that have no twin. PC code is taken to equal the disc's; "disc" is the address of the twin there.
Verdicts: ported, same (no effect: the disc, and so the PC, does the same), not_needed (Xbox, store, achievements, helpers), left_out (a known
difference that was left out on purpose), missing, unknown."""
import array, collections, json, os, pickle, re, struct, sys
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import x360match as M

ROOT = M.ROOT
OUT = os.path.join(ROOT, "data", "tu_functions.tsv")
VERDICTS = ("ported", "same", "not_needed", "left_out", "missing", "unknown")
SCHEDULING = ("off", "bc", "st")


class Account:
    def __init__(s):
        s.A, s.B = M.Side("disc.pe"), M.Side("tu.pe")
        m = pickle.load(open(os.path.join(M.X, "match.pkl"), "rb"))
        s.res = {r["tu"]: r for r in m["res"]}
        s.match = {r["tu"]: r["disc"] for r in m["res"] if r["disc"]}
        s.dmap, s.vt, s.vp = m["dmap"], m["vt"], m["vp"]
        load = lambda n: json.load(open(os.path.join(M.X, n)))
        s.kind = {int(f["tu"], 16): f["kind"] for f in load("fdiff.json")}
        s.shifts = collections.defaultdict(set)  # (is a constant, TU value, disc value) -> functions
        for r in m["res"]:
            for d in r["diff"] or []:
                if d[0] in ("off", "imm", "stack"):
                    s.shifts[d[0] == "imm", d[2], d[3]].add(r["tu"])
        tiny = lambda S, f: hash(tuple((t[0], t[2] if t[1] != "call" else 0) for t in S.tok[f]))
        s.tinyA = {}
        for f in s.A.starts:
            if s.A.size[f] <= 24:
                s.tinyA.setdefault(tiny(s.A, f), f)
        s.tinyB = {f: s.tinyA.get(tiny(s.B, f)) for f in s.B.starts if s.B.size[f] <= 24}
        s.tinyA = {f: s.tinyA[tiny(s.A, f)] for f in s.A.starts if s.A.size[f] <= 24}
        s.bags, s.bagsB = {}, {}
        s.callers = collections.defaultdict(set)
        for f, t in s.B.tok.items():
            for _, k, v in t:
                if k in ("call", "fn") and v in s.B.size:
                    s.callers[v].add(f)
        s.classes(load("classes_tu.json"), load("classes_disc.json"))
        s.twins()

    def classes(s, tu, disc):
        """names of the virtual tables, by the function that creates an object of the class"""
        s.name = {int(c["id"], 16): n for n, c in tu.items()}
        s.newcls = {n for n in tu if n not in disc}
        s.vtname, s.creates = {}, {}
        for n, c in sorted(tu.items(), key=lambda t: t[1]["size"]):
            if c["create"] and c["size"] < 0x100000:
                f = int(c["create"], 16)
                s.creates[f] = n
                calls = [v for _, k, v in s.B.tok.get(f, ()) if k == "call"]
                for g in [f] + calls:
                    for _, k, v in s.B.tok.get(g, ()):
                        if k == "data" and v in s.vt:
                            s.vtname.setdefault(v, n)
        s.slots = collections.defaultdict(list)
        for v, t in s.vt.items():
            for i, f in enumerate(t):
                s.slots[f].append((v, i))
        s.tables = collections.defaultdict(list)  # other tables with addresses of functions
        words = array.array("I", s.B.im.d[:0xE91A00])
        words.byteswap()
        for lo, hi in ((0x400, 0xEC200), (0xCE0000, 0xE91A00)):
            for i in range(lo // 4, hi // 4):
                if words[i] in s.B.size:
                    s.tables[words[i]].append(M.BASE + 4 * i)

    def canon(s, S, t):
        """what a call target is on the disc; negative = only in the TU; None = register saving"""
        if t not in S.size:
            return None
        if S is s.A:
            return s.tinyA.get(t, t)
        return s.tinyB.get(t) or s.match.get(t, -t)

    def shifted(s, d):
        """a field that moved or a size that grew: the same pair of numbers occurs elsewhere"""
        k, p, q = d[0], d[-2], d[-1]
        if k == "stack":
            return True
        if k not in ("off", "imm") or p == q:
            return False
        if len(s.shifts.get((k == "imm", p, q), ())) >= 3:
            return True
        near = lambda: sum(len(s.shifts.get((i, p + e, q + e), ())) for i in (False, True) for e in range(-32, 36, 4))
        return (k == "off" or p > 0x20) and (p - q) % 4 == 0 and near() >= 3

    def bag(s, S, f):
        c = collections.Counter()
        for w, k, v in S.tok[f]:
            op = w >> 26
            if op == 16 and w >> 21 & 31 not in (16, 18, 20):
                c["bc", 0] += 1
            elif op in (36, 37, 38, 39, 44, 45, 52, 53, 54, 55, 62) and k != "stack":
                c["st", 0] += 1
            if w == 0x4E800421:
                c["vcall", 0] += 1
            if k in ("call", "fn"):
                t = s.canon(S, v)
                if t is not None:
                    c["call", t] += 1
            elif k in ("str", "id"):
                c[k, v] += 1
            elif k == "const" and not (len(v) == 4 and M.BASE < struct.unpack(">I", v)[0] < 0x82EC0000):
                c[k, v] += 1
            elif k == "data":
                c[k, v if S is s.A else s.dmap.get(v, -v)] += 1
            elif k == "imm" and op in (7, 10, 11, 12, 13, 14) and v not in (0, 1, -1):
                c[k, v] += 1
            elif k == "off" and v:
                c[k, v] += 1
        return c

    def bagB(s, f):
        if f not in s.bagsB:
            s.bagsB[f] = s.bag(s.B, f)
        return s.bagsB[f]

    def bagA(s, f):
        if f not in s.bags:
            s.bags[f] = s.bag(s.A, f)
        return s.bags[f]

    def delta(s, x, y):
        """what TU function x has more and less than disc function y, without moved fields"""
        p, q = s.bagB(x), s.bagA(y)
        add, rem = p - q, q - p
        by = collections.Counter(k[1] - l[1] for k in add for l in rem if k[0] == l[0] == "off")
        for k in list(add):
            if k[0] not in ("off", "imm"):
                continue
            for l in sorted((l for l in rem if l[0] == k[0]), key=lambda l: -by[k[1] - l[1]]):
                g = k[1] - l[1]
                if s.shifted((k[0], k[1], l[1])) or k[0] == "off" and (by[g] >= 2 or abs(k[1]) > 0x40 and 0 < g < 0x140):
                    n = min(add[k], rem[l])
                    add[k] -= n
                    rem[l] -= n
        return +add, +rem

    def twins(s):
        """more twins: the one unknown call in a pair of functions, if the two are alike"""
        used = set(s.match.values())
        s.late = {}

        def alike(x, y):
            p, q = s.bagB(x), s.bagA(y)
            return sum((p & q).values()) / max(sum((p | q).values()), 1)
        todo = [x for x, y in s.match.items() if s.B.size[x] > 24 and y in s.A.size and s.res[x]["diff"] != []]
        while True:
            votes = collections.defaultdict(collections.Counter)
            for x in todo:
                y = s.match[x]
                if not any(k[0] == "call" and k[1] < 0 for k in s.bagB(x)):
                    continue
                a, b = s.delta(x, y)
                a = [-k[1] for k in a if k[0] == "call" and k[1] < 0 and s.B.size.get(-k[1], 0) > 24]
                b = [k[1] for k in b if k[0] == "call" and k[1] not in used and s.A.size.get(k[1], 0) > 24]
                for c in a:
                    for d in b:
                        v = alike(c, d)
                        near = min(s.B.size[c], s.A.size[d]) / max(s.B.size[c], s.A.size[d]) > 0.5
                        if len(a) == len(b) == 1 and near and v > 0.2 or v > 0.45:
                            votes[c][d] += v
            n = 0
            for c, v in votes.items():
                d = v.most_common(1)[0][0]
                if d not in used and c not in s.match:
                    s.match[c] = s.late[c] = d
                    used.add(d)
                    n += 1
                    todo.append(c)
                    for f in s.callers[c]:
                        s.bagsB.pop(f, None)
            if not n:
                break

    def differs(s, x):
        """(differences that matter, as short texts) of a function with a twin"""
        r, y = s.res[x], s.match[x]
        show = lambda k, v: s.name.get(v, "%x" % v) if k == "id" else "%x" % v if isinstance(v, int) and v >= 0 else \
            "new %x" % -v if k == "call" else v.hex() if isinstance(v, bytes) else str(v)[:40]
        if x not in s.late and r["diff"] is not None and not any(d[0] == "shape" and isinstance(d[2], int) for d in r["diff"]):
            out = []
            for d in r["diff"]:
                k, _, p, q = d
                if s.shifted(d) or k == "data" and (p >= s.B.d0 or s.vp.get(p) == q):
                    continue
                if k in ("call", "fn"):
                    p, q = s.canon(s.B, p), s.canon(s.A, q)
                    if p == q or p is None or q is None:
                        continue
                    k = "call"
                if k in ("shape", "str", "const") and {type(p), type(q)} != {bytes} or k == "const" and M.BASE < struct.unpack(">I", p[:4])[0] < 0x82EC0000:
                    continue  # a structure offset read together with a stale upper half; not an address
                out.append("%s %s/%s" % (k, show(k, p), show(k, q)))
            return out
        a, b = s.delta(x, y)
        n = {t: sum(v for k, v in t2.items() if k[0] == "data") for t, t2 in (("a", a), ("b", b))}
        out = []
        for g, d, o in (("+", a, n["a"] <= n["b"]), ("-", b, n["b"] <= n["a"])):
            out += ["%s%s %s" % (g, k[0], show(*k)) for k in d if k[0] != "off" and not (k[0] == "data" and o)]
        return out

    def owner(s, x):
        if x in s.creates:
            return "create " + s.creates[x]
        o = ["%s@%d" % (s.vtname.get(v, "%x" % v), i) for v, i in s.slots.get(x, ())]
        return o[0] if o else "table %x" % s.tables[x][0] if x in s.tables else ""

    def rule(s, x):
        """(verdict, reason) if a rule is safe, else None"""
        if x in s.match:
            d = s.differs(x)
            if not d:
                return "same", "same code" if s.res[x]["diff"] is not None and x not in s.late else "same but for the order"
        cls = s.owner(x).replace("create ", "").split("@")[0]
        if "PopAchievement" in cls:
            return "not_needed", "achievements"
        return None

    def inherit(s, x, done):
        """thin code around another function: destructors that free the memory, functions that create an object, exit handlers"""
        if s.B.size[x] > 200 or x not in s.match:
            return None
        d = s.differs(x)
        if any(re.match(r"\+?(str|const|bc|vcall|imm)", t) and not t.startswith("imm") for t in d):
            return None
        c = [-t for t in (s.canon(s.B, v) for _, k, v in s.B.tok[x] if k in ("call", "fn")) if t is not None and t < 0]
        c += [v for _, k, v in s.B.tok[x] if k in ("call", "fn") and v in done and v != x]
        c = [v for v in dict.fromkeys(c) if v in done]
        c = [v for v in c if done[v][0] != "same"] or c
        if c and len({done[v][0] for v in c}) == 1:
            return done[c[0]][0], "thin code around %x" % c[0]


def read():
    rows = {}
    if os.path.exists(OUT):
        for l in open(OUT, encoding="utf-8"):
            f = l.rstrip("\n").split("\t")
            if re.fullmatch("82[0-9a-f]{6}", f[0]):
                rows[int(f[0], 16)] = f
    return rows


def main():
    s = Account()
    if sys.argv[1:2] == ["show"]:
        for a in sys.argv[2:]:
            x = int(a, 16)
            print(a, s.kind.get(x, "leaf"), "size", s.B.size[x], "disc", "%x" % s.match.get(x, 0), s.owner(x), "callers",
                  " ".join("%x" % c for c in sorted(s.callers[x])[:6]))
            print("   ", s.differs(x) if x in s.match else {k: v for k, v in s.bag(s.B, x).items() if k[0] in ("call", "str", "id")})
        return
    hand = {x: (f[7], f[9]) for x, f in read().items() if f[8] == "hand"}
    for p in sys.argv[2:] if sys.argv[1:2] == ["merge"] else ():
        for l in open(p, encoding="utf-8"):
            f = l.rstrip("\r\n").split("\t")
            if len(f) >= 3 and re.fullmatch("(0x)?82[0-9a-fA-F]{6}", f[0]):
                hand[int(f[0], 16)] = (f[1], f[2])
    done, rows = {}, [x for x in s.B.starts if s.kind.get(x) in ("new", "modified", "changed") or s.kind.get(x) is None and x not in s.match and (s.B.size[x] > 8 or x in s.callers or x in s.slots or x in s.tables)]  # 8 bytes: records of exception handlers
    by = {}
    for x in rows:
        v = hand.get(x) or s.rule(x)
        if v:
            done[x], by[x] = v, "hand" if x in hand else "rule"
    more = True
    while more:
        more = False
        for x in rows:
            if x not in done:
                v = s.inherit(x, done)
                if v:
                    done[x], by[x], more = v, "rule", True
    count, plain = collections.Counter(), 0
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write("# generated by tools/research/tu_account.py; addresses in hex; only rows with by = hand are written by hand\n")
        f.write("tu\tkind\tsize\tdisc\tclass or table\tcallers\tdifference\tverdict\tby\treason\n")
        for x in rows:
            k = s.kind.get(x, "leaf")
            v = done.get(x, ("unknown", ""))
            if k == "changed" and v[0] == "same" and by.get(x) == "rule":
                plain += 1
                continue
            count[k, v[0]] += 1
            d = s.differs(x) if x in s.match else []
            c = sorted(s.callers[x])
            d = re.sub(r"[^ -~]", ".", "; ".join(d[:4])) + ("; ..." if len(d) > 4 else "")
            f.write("\t".join(["%x" % x, k, str(s.B.size[x]), "%x" % s.match[x] if x in s.match else "", s.owner(x),
                               " ".join("%x" % y for y in c[:3]) + (" +%d" % (len(c) - 3) if len(c) > 3 else ""), d, v[0], by.get(x, ""), v[1]]) + "\n")
    print("changed, but the same code:", plain)
    for k, n in sorted(count.items()):
        print(*k, n)


if __name__ == "__main__":
    main()
