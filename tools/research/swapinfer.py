"""Infer per-class byte-swap maps (Xbox 360 -> PC) from paired forges.

Each serialized object is matched by entry id + object id between a PC forge
and its 360 counterpart.  For every pair of equal-length payloads we compute,
at each offset o, which unit widths w in {1,2,4,8} satisfy
reverse(x360[o:o+w]) == pc[o:o+w] (a bitmask whose bit values equal the
widths).  Masks of all instances of a class are ANDed, so a width survives
only if every instance agrees; zero runs and palindromic values in one
instance get resolved by the others.  A DP then picks a segmentation
(fewest units, w8 only when 4+4 fails).  Where no width fits every instance
the majority width (>= half of the sampled instances) is used and counted as
"majority" (the value itself differs between platforms in some instances);
bytes that not even a majority explains are "differs" (width -1).  Bytes
covered by more than one usable unit are "ambiguous".

Object envelope (verified on both platforms):
  u32 class_id (CRC32 of the class name), u32 size, u32 name_len,
  char name[name_len], u8 flag, [flag==1: extra block], body[size]
The body begins with u32 object_id, u32 class_id.  Maps are body-relative;
the envelope swaps as 4,4,4,1*name_len,1.  Extra blocks are analysed as the
pseudo-class "extra".

Variable-length bodies are described by a small program learned from a
sample of instances, left to right:
  fixed   n bytes with a map
  array   u32 count (last 4 bytes of the preceding fixed op), count * stride
          bytes, element map
  objects u32 count, then count * ([prefix bytes] + inline object)
  object  one inline object (object_id + class_id + body of a class whose
          program is complete)
  rest    unexplained remainder (stop)
Programs are relearned until no further class becomes complete, so inline
objects of classes learned in earlier passes can be skipped.

Usage: python tools/research/swapinfer.py [--suffix POP0WORLD ...] [--out path]
                                 [--classes ids.txt] [--exe PC.exe]
"""
from __future__ import annotations

import argparse
import json
import os
import random
import re
import struct
import sys
import time
import zlib
from dataclasses import dataclass, field

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile
import forge
import games

PC_DIR = games.STEAM
X360_DIR = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "assets", "base")
SUFFIXES = ["BASE", "POP0WORLD", "DE", "HC", "JCT", "LR", "OB", "RC", "lod"]
DEFAULT_OUT = os.path.join(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))), "out", "traces", "swapmap.json")

WIDTHS = (8, 4, 2, 1)
COST = {1: 1.0, 2: 1.0, 4: 1.0, 8: 2.1}  # fewest units; w8 only if 4+4 fails
MAJORITY_COST = 3.0
DIFF = -1  # map unit "no width fits" (1 byte)
ZERO_IS_ONE = bytes([1] + [0] * 255)
SAMPLE_CAP = 200          # instances kept per class for variable-length analysis
SEARCH_CAP = 40           # instances used while searching for arrays/objects
SAMPLE_MAX_BODY = 256 * 1024
MASK_MAX_BODY = 4 * 1024 * 1024
WINDOW = 4096             # bytes examined per step when looking for an event
MAX_STRIDE = 1024


def u32(b: bytes, o: int) -> int:
    return struct.unpack_from("<I", b, o)[0]


# ---------------------------------------------------------------- masks

def swap_mask(pc: bytes, x: bytes) -> bytes:
    """Per offset: OR of widths w with reverse(x[o:o+w]) == pc[o:o+w]."""
    n = len(pc)
    if n == 0:
        return b""
    pci = int.from_bytes(pc, "big")
    eq = {}
    for d in range(-7, 8):
        if abs(d) >= n:
            eq[d] = bytes(n)
            continue
        xs = x[d:] + bytes(d) if d >= 0 else bytes(-d) + x[:n + d]
        eq[d] = (pci ^ int.from_bytes(xs, "big")).to_bytes(n, "big").translate(ZERO_IS_ONE)
    total = 0
    for w in WIDTHS:
        acc = -1
        for k in range(w):
            acc &= int.from_bytes(eq[w - 1 - 2 * k][k:] + bytes(k), "big")
        total |= acc * w  # bytes are 0/1, so *w sets bit w without carries
    m = bytearray(total.to_bytes(n, "big"))
    for o in range(max(0, n - 7), n):
        for w in (2, 4, 8):
            if o + w > n:
                m[o] &= ~w & 0xFF
    return bytes(m)


def and_masks(masks, n=None) -> bytes:
    masks = list(masks)
    if n is None:
        n = min(len(m) for m in masks)
    acc = -1
    for m in masks:
        acc &= int.from_bytes(m[:n], "big")
    return acc.to_bytes(n, "big") if n else b""


def vote_mask(masks, n=None) -> bytes:
    """Widths valid in at least half of the (first 255) masks."""
    masks = list(masks)[:255]
    if n is None:
        n = min(len(m) for m in masks)
    if not n:
        return b""
    ones = int.from_bytes(b"\x01" * n, "big")
    ints = [int.from_bytes(m[:n], "big") for m in masks]
    thr = (len(ints) + 1) // 2
    table = bytes(1 if i >= thr else 0 for i in range(256))
    out = 0
    for bit, w in enumerate((1, 2, 4, 8)):
        cnt = 0
        for v in ints:
            cnt += (v >> bit) & ones
        out |= int.from_bytes(cnt.to_bytes(n, "big").translate(table), "big") * w
    return out.to_bytes(n, "big")


# ---------------------------------------------------------------- segmentation

@dataclass
class Seg:
    units: list       # (offset, width); width DIFF = unexplained byte
    diff: int         # bytes no width explains
    majority: int     # bytes explained only by the majority vote
    ambiguous: int
    amb_ranges: list

    @property
    def length(self):
        return sum(1 if w == DIFF else w for _, w in self.units)

    def first_diff(self):
        for o, w in self.units:
            if w == DIFF:
                return o
        return self.length

    def json(self) -> dict:
        d = {"len": self.length, "map": rle(self.units), "ambiguous": self.ambiguous,
             "majority": self.majority, "differs": self.diff}
        if self.amb_ranges:
            d["ambiguous_ranges"] = self.amb_ranges[:64]
        return d


def segment(mask: bytes, vote: bytes = None) -> Seg:
    n = len(mask)
    if vote is None:
        vote = mask
    best = [0.0] * (n + 1)
    choice = [0] * n
    for o in range(n - 1, -1, -1):
        m, v = mask[o], vote[o]
        b, c = 1000.0 + best[o + 1], DIFF
        for w in WIDTHS:
            if o + w > n:
                continue
            if m & w:
                x = COST[w] + best[o + w]
            elif v & w:
                x = COST[w] + MAJORITY_COST + best[o + w]
            else:
                continue
            if x < b:
                b, c = x, w
        best[o], choice[o] = b, c
    units, o, maj = [], 0, 0
    while o < n:
        w = choice[o]
        units.append((o, w))
        if w != DIFF and not mask[o] & w:
            maj += w
        o += 1 if w == DIFF else w
    # ambiguity: a byte covered by >1 usable unit (unit start reachable from 0)
    reach = bytearray(n + 1)
    reach[0] = 1
    cover = bytearray(n)
    for o in range(n):
        if not reach[o]:
            continue
        m = mask[o] or vote[o]
        if not m:
            reach[o + 1] = 1
            continue
        for w in WIDTHS:
            if m & w and o + w <= n:
                reach[o + w] = 1
                for i in range(o, o + w):
                    if cover[i] < 2:
                        cover[i] += 1
    ranges = []
    amb = 0
    for i in range(n):
        if cover[i] > 1:
            amb += 1
            if ranges and ranges[-1][0] + ranges[-1][1] == i:
                ranges[-1][1] += 1
            else:
                ranges.append([i, 1])
    diff = sum(1 for _, w in units if w == DIFF)
    return Seg(units, diff, maj, amb, ranges)


def rle(units) -> list:
    out = []
    for _, w in units:
        if out and out[-1][0] == w:
            out[-1][1] += 1
        else:
            out.append([w, 1])
    return out


# ---------------------------------------------------------------- collection

def split_envelope(p: bytes, e: str):
    """-> (body_start, name_end, flag) or None."""
    if len(p) < 13:
        return None
    _, size, nl = struct.unpack_from(e + "III", p)
    if nl > 4096 or 13 + nl + size > len(p):
        return None
    flag = p[12 + nl]
    start = len(p) - size
    if flag == 0 and start != 13 + nl:
        return None
    return start, 13 + nl, flag


def header_ok(p: bytes, q: bytes, name_end: int) -> bool:
    """cls/size/name_len swap as u32, name and flag are copied."""
    return all(p[o:o + 4] == q[o:o + 4][::-1] for o in (0, 4, 8)) and p[12:name_end] == q[12:name_end]


@dataclass
class ClassStats:
    cid: object
    n: int = 0            # equal-length pairs analysed
    n_diff: int = 0       # pairs whose payload lengths differ
    n_noenv: int = 0      # envelope did not parse (whole payload used as body)
    n_hdrbad: int = 0     # envelope present but header bytes do not swap 4,4,4,1..
    lens: dict = field(default_factory=dict)     # body len -> count
    fixmask: int = None   # AND of all masks while every body has the same length
    sample: list = field(default_factory=list)   # (pc_body, x_body)
    seen: int = 0
    diff_sample: list = field(default_factory=list)  # (pc, x) prefixes of unequal pairs

    def add_body(self, pc: bytes, x: bytes, rng):
        self.n += 1
        n = len(pc)
        self.lens[n] = self.lens.get(n, 0) + 1
        if len(self.lens) > 1 or n > MASK_MAX_BODY:
            self.fixmask = None
        elif self.fixmask is None:
            if self.n == 1:
                self.fixmask = int.from_bytes(swap_mask(pc, x), "big")
        else:
            self.fixmask &= int.from_bytes(swap_mask(pc, x), "big")
        if n <= SAMPLE_MAX_BODY:
            self.seen += 1
            if len(self.sample) < SAMPLE_CAP:
                self.sample.append((pc, x))
            else:
                j = rng.randrange(self.seen)
                if j < SAMPLE_CAP:
                    self.sample[j] = (pc, x)


def forge_paths(suffix: str, pc_dir: str, x_dir: str):
    if suffix.upper() == "BASE":
        return os.path.join(pc_dir, "DataPC.forge"), os.path.join(x_dir, "Data360.forge")
    return os.path.join(pc_dir, f"DataPC_{suffix}.forge"), os.path.join(x_dir, f"Data360_{suffix}.forge")


def collect(suffixes, pc_dir, x_dir, stats: dict, totals: dict, rng):
    for suf in suffixes:
        pcp, xp = forge_paths(suf, pc_dir, x_dir)
        if not (os.path.exists(pcp) and os.path.exists(xp)):
            print(f"warn: missing pair for {suf}", file=sys.stderr)
            continue
        t0 = time.time()
        pf, xf = forge.Forge.open(pcp), forge.Forge.open(xp)
        xents = {e.id: e for e in xf.entries}
        names = {}
        for e in xf.entries:
            names.setdefault(e.name, []).append(e)
        n_ent = n_obj = 0
        for ent in pf.entries:
            xent = xents.get(ent.id)
            if xent is None and ent.name and len(names.get(ent.name, ())) == 1:
                xent = names[ent.name][0]  # ids differ in some forges (POP0WORLD)
                totals["entry_paired_by_name"] += 1
            if xent is None:
                totals["entry_unpaired"] += 1
                continue
            rp, rx = pf.read(ent), xf.read(xent)
            if rp[:8] != b"FILEDATA" or rx[:8] != b"FILEDATA":
                totals["entry_not_filedata"] += 1
                continue
            try:
                dp, dx = datafile.DataFile.parse(rp), datafile.DataFile.parse(rx)
            except Exception:
                totals["entry_parse_error"] += 1
                continue
            n_ent += 1
            xobjs = dict(dx.objects)
            for oid, p in dp.objects:
                q = xobjs.get(oid)
                if q is None:
                    totals["object_unpaired"] += 1
                    continue
                if len(p) < 4 or p[:4] != q[:4][::-1]:
                    totals["object_class_mismatch"] += 1
                    continue
                n_obj += 1
                cid = u32(p, 0)
                st = stats.get(cid) or stats.setdefault(cid, ClassStats(cid))
                if len(p) != len(q):
                    st.n_diff += 1
                    if len(st.diff_sample) < 20:
                        st.diff_sample.append((p[:4096], q[:4096]))
                    continue
                env = split_envelope(p, "<")
                if env is None or split_envelope(q, ">") != env:
                    st.n_noenv += 1
                    st.add_body(p, q, rng)
                    continue
                start, name_end, flag = env
                if not header_ok(p, q, name_end):
                    st.n_hdrbad += 1
                if flag and start > name_end:
                    ex = stats.get("extra") or stats.setdefault("extra", ClassStats("extra"))
                    ex.add_body(p[name_end:start], q[name_end:start], rng)
                st.add_body(p[start:], q[start:], rng)
        totals["objects_paired"] += n_obj
        print(f"{suf}: {n_ent} entries, {n_obj} objects, {time.time() - t0:.1f}s", file=sys.stderr)


# ---------------------------------------------------------------- programs

@dataclass
class Program:
    ops: list
    complete: bool
    explained: float = 0.0
    blocked_on: object = None


def consume(progs: dict, pc: bytes, pos: int, depth: int = 0):
    """Skip one inline object (object_id, class_id, ...) at pos -> end or None."""
    if depth > 32 or pos + 8 > len(pc):
        return None
    prog = progs.get(u32(pc, pos + 4))
    if prog is None or not prog.complete:
        return None
    return run_ops(progs, prog.ops, pc, pos, depth)


def run_ops(progs, ops, pc, pos, depth=0):
    for op in ops:
        k = op["op"]
        if k == "fixed":
            pos += op["len"]
        elif k == "array":
            pos += u32(pc, pos - 4) * op["stride"]
        elif k == "objects":
            for _ in range(u32(pc, pos - 4)):
                pos = consume(progs, pc, pos + op["prefix"], depth + 1)
                if pos is None:
                    return None
        elif k == "object":
            pos = consume(progs, pc, pos, depth + 1)
            if pos is None:
                return None
        else:
            return None
        if pos > len(pc):
            return None
    return pos


def fixed_op(masks, n) -> dict:
    s = segment(and_masks(masks, n), vote_mask(masks, n))
    return dict(op="fixed", **s.json())


def continuation(bodies, masks, ends) -> float:
    """Score how well instances agree after per-instance end offsets.
    -1 invalid, 1e9 all exactly at the end, else consistent run length."""
    rem = [len(b) - e for b, e in zip(bodies, ends)]
    if min(rem) < 0:
        return -1
    if max(rem) == 0:
        return 1e9
    if min(rem) == 0:
        return -1
    n = min(64, min(rem))
    am = [m[e:e + n] for m, e in zip(masks, ends)]
    run = segment(and_masks(am)).first_diff()
    if run < min(n, 8):
        return -1
    return run + (1e6 if len(set(rem)) == 1 else 0)


def find_event(bodies, masks, cur, limit, progs, andm):
    """Earliest array / inline object explaining the variation -> (r, op, ends)."""
    rem = [len(b) - c for b, c in zip(bodies, cur)]
    for r in range(0, limit + 1):
        cands = []
        # inline object at r (objid, class id both swap as u32)
        if r + 8 <= min(min(rem), len(andm)) and andm[r] & 4 and andm[r + 4] & 4:
            ends = [consume(progs, b, c + r) for b, c in zip(bodies, cur)]
            if None not in ends:
                sc = continuation(bodies, masks, ends)
                if sc >= 0:
                    cls = sorted({u32(b, c + r + 4) for b, c in zip(bodies, cur)})
                    cands.append((sc, {"op": "object", "classes": [f"0x{x:08x}" for x in cls]}, ends))
        # u32 count at r
        if r + 4 <= min(min(rem), len(andm)) and andm[r] & 4:
            cs = [u32(b, c + r) for b, c in zip(bodies, cur)]
            avail = [n - r - 4 for n in rem]
            if len(set(cs)) > 1 and all(c <= a for c, a in zip(cs, avail)):
                base = [c + r + 4 for c in cur]
                bmax = min([a // c for c, a in zip(cs, avail) if c] + [MAX_STRIDE])
                for stride in range(1, bmax + 1):
                    ends = [b0 + c * stride for b0, c in zip(base, cs)]
                    sc = continuation(bodies, masks, ends)
                    if sc < 0:
                        continue
                    elems = [m[b0 + k * stride:b0 + (k + 1) * stride]
                             for m, b0, c in zip(masks, base, cs) for k in range(min(c, 64))][:2000]
                    es = segment(and_masks(elems), vote_mask(elems))
                    if es.diff:
                        continue
                    cands.append((sc, {"op": "array", "stride": stride, "elem": es.json()}, ends))
                for prefix in (0, 1):
                    ends = []
                    for b, b0, c in zip(bodies, base, cs):
                        pos = b0
                        for _ in range(c):
                            pos = consume(progs, b, pos + prefix)
                            if pos is None:
                                break
                        ends.append(pos)
                    if None in ends:
                        continue
                    sc = continuation(bodies, masks, ends)
                    if sc >= 0:
                        cls = sorted({u32(b, b0 + prefix + 4) for b, b0, c in zip(bodies, base, cs) if c})
                        cands.append((sc, {"op": "objects", "prefix": prefix,
                                           "classes": [f"0x{x:08x}" for x in cls]}, ends))
        if cands:
            sc, op, ends = max(cands, key=lambda t: t[0])
            return r, op, ends
    return None


def learn(cid, bodies, masks, progs, known) -> Program:
    """Learn a left-to-right program explaining all sample bodies."""
    cur = [0] * len(bodies)
    ops = []
    total = sum(len(b) for b in bodies) or 1
    for _ in range(64):
        rem = [len(b) - c for b, c in zip(bodies, cur)]
        if max(rem) == 0:
            return Program(ops, True, 1.0)
        if min(rem) == max(rem):
            ops.append(fixed_op([m[c:] for m, c in zip(masks, cur)], rem[0]))
            return Program(ops, True, 1.0)
        # search on a subset of the most diverse instances, then verify on all
        order = sorted(range(len(bodies)), key=lambda i: rem[i])
        pick = sorted(set(order[:SEARCH_CAP // 2] + order[-(SEARCH_CAP // 2):]))
        sb = [bodies[i] for i in pick]
        sm = [masks[i] for i in pick]
        sc = [cur[i] for i in pick]
        n = min(min(rem), WINDOW)
        am = [m[c:c + n] for m, c in zip(sm, sc)]
        andm = and_masks(am, n)
        run = segment(andm, vote_mask(am, n)).first_diff()
        strict = segment(and_masks([m[c:c + n] for m, c in zip(masks, cur)], n)).first_diff()
        ev = find_event(sb, sm, sc, min(run, n), progs, andm)
        if ev is not None:
            r, op, _ = ev
            # verify on the whole sample
            head = r + 4 if op["op"] in ("array", "objects") else r
            ends = [run_ops(progs, [{"op": "fixed", "len": head}, op], b, c) for b, c in zip(bodies, cur)]
            if None in ends or continuation(bodies, masks, ends) < 0:
                ev = None
        if ev is None:
            # first inline class id (known or named) in the consistent region
            blocked = None
            for r in range(0, min(run, n) - 7):
                cl = {u32(b, c + r + 4) for b, c in zip(sb, sc)} - {cid}
                if cl and cl <= known and andm[r] & 4 and andm[r + 4] & 4:
                    blocked = min(cl)
                    break
            if strict:  # only bytes every instance agrees on
                ops.append(fixed_op([m[c:] for m, c in zip(masks, cur)], strict))
                cur = [c + strict for c in cur]
            ops.append({"op": "rest", "blocked_on": f"0x{blocked:08x}" if blocked is not None else None})
            return Program(ops, False, sum(cur) / total, blocked)
        if head:
            ops.append(fixed_op([m[c:] for m, c in zip(masks, cur)], head))
        ops.append(op)
        cur = ends
    ops.append({"op": "rest", "blocked_on": None})
    return Program(ops, False, sum(cur) / total)


# ---------------------------------------------------------------- analysis

def confidence(resolved: float, n: int) -> float:
    return round(max(0.0, resolved) * (1 - 0.5 ** n), 3)


def analyse_all(stats: dict, names: dict, log) -> dict:
    """-> {cid: result dict}; learns programs with a fixpoint over nesting."""
    known = {c for c in stats if isinstance(c, int)} | set(names)
    progs, res, pending = {}, {}, {}
    for c, st in stats.items():
        r = {"instances": st.n, "len_mismatch_pairs": st.n_diff}
        if st.n_noenv:
            r["no_envelope"] = st.n_noenv
        if st.n_hdrbad:
            r["header_bad"] = st.n_hdrbad
        res[c] = r
        if st.n == 0:
            r["length"] = "platform-specific"
            r["confidence"] = 0.0
            if st.diff_sample:
                masks = [swap_mask(p[:len(x)], x[:len(p)]) for p, x in st.diff_sample]
                r["prefix_consistent"] = segment(and_masks(masks)).first_diff()
            continue
        lens = sorted(st.lens)
        if len(lens) == 1 and st.fixmask is not None:
            n = lens[0]
            vote = vote_mask([swap_mask(p, x) for p, x in st.sample]) if st.sample else None
            s = segment(st.fixmask.to_bytes(n, "big") if n else b"", vote)
            r.update({"length": "fixed", "body_len": n, **s.json(),
                      "consistent": s.diff == 0 and s.majority == 0})
            r["confidence"] = confidence(1 - (s.ambiguous + s.diff + s.majority) / n if n else 1.0, st.n)
            if c != "extra":
                progs[c] = Program([{"op": "fixed", "len": n}], True, 1.0)
            continue
        blens = [len(p) for p, _ in st.sample] or lens
        r.update({"length": "variable", "body_len": [min(blens), max(blens)],
                  "distinct_lengths": len(st.lens), "sampled": len(st.sample),
                  "common_lengths": sorted(st.lens.items(), key=lambda t: -t[1])[:5]})
        if st.sample:
            pending[c] = ([p for p, _ in st.sample], [swap_mask(p, x) for p, x in st.sample])
        else:
            r["confidence"] = 0.0
    for npass in range(1, 9):
        t0 = time.time()
        new = 0
        for c, (bodies, masks) in pending.items():
            if c in progs and progs[c].complete:
                continue
            pr = learn(c, bodies, masks, progs, known)
            if pr.complete and c != "extra":
                new += 1
            if c != "extra":
                progs[c] = pr
            res[c]["structure"] = {"explained": round(pr.explained, 3), "complete": pr.complete,
                                   "program": pr.ops}
            res[c]["confidence"] = confidence(pr.explained, stats[c].n)
        log(f"pass {npass}: {new} more variable classes complete ({time.time() - t0:.0f}s)")
        if not new:
            break
    return res


def class_names(exe: str) -> dict:
    names = {}
    if not exe or not os.path.exists(exe):
        return names
    with open(exe, "rb") as fh:
        data = fh.read()
    for m in re.finditer(rb"[A-Za-z_][A-Za-z0-9_:]{2,80}", data):
        s = m.group()
        names.setdefault(zlib.crc32(s), s.decode())
    return names


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--suffix", action="append", help="forge suffix (repeatable); BASE = DataPC/Data360.forge")
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--classes", help="file of class ids (hex, one per line) to restrict output")
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--x360-dir", default=X360_DIR)
    ap.add_argument("--exe", default=os.path.join(PC_DIR, "PrinceOfPersia_Launcher.exe"),
                    help="PC executable scanned for class names (CRC32)")
    ap.add_argument("--seed", type=int, default=1)
    args = ap.parse_args(argv)
    t0 = time.time()
    log = lambda s: print(s, file=sys.stderr)  # noqa: E731
    rng = random.Random(args.seed)
    stats = {}
    totals = {k: 0 for k in ("objects_paired", "entry_paired_by_name", "entry_unpaired", "entry_not_filedata",
                             "entry_parse_error", "object_unpaired", "object_class_mismatch")}
    collect(args.suffix or SUFFIXES, args.pc_dir, args.x360_dir, stats, totals, rng)
    t1 = time.time()
    names = class_names(args.exe)
    res = analyse_all(stats, names, log)
    want = None
    if args.classes:
        with open(args.classes) as fh:
            want = {int(ln.split("#")[0].strip(), 16) for ln in fh if ln.split("#")[0].strip()}
    result = {"_meta": {
        "envelope": "u32 cls, u32 size, u32 name_len, name[name_len] (w1), u8 flag, [extra], body[size]",
        "map_format": "body-relative run-length list of [width, units]; width -1 = byte that does "
                      "not swap consistently; width-1 runs count bytes",
        "suffixes": args.suffix or SUFFIXES, "totals": totals}}
    keys = sorted((c for c in res if isinstance(c, int)), key=lambda c: -stats[c].n)
    if "extra" in res:
        keys.append("extra")
    for c in keys:
        if want is not None and c not in want:
            continue
        r = res[c]
        r["name"] = names.get(c) if isinstance(c, int) else "envelope extra block"
        result[c if c == "extra" else f"0x{c:08x}"] = r
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    with open(args.out, "w") as fh:
        json.dump(result, fh, indent=1)
    summarize(result, t1 - t0, time.time() - t1)


def summarize(result: dict, t_collect: float, t_analyse: float):
    rows = {k: v for k, v in result.items() if k != "_meta"}
    cat = {}
    for k, v in rows.items():
        L = v.get("length")
        if L == "fixed":
            c = ("fixed/consistent" if v["consistent"] and not v["ambiguous"] else
                 "fixed/consistent, ambiguous" if v["consistent"] else
                 "fixed/majority-only" if not v["differs"] else "fixed/differs")
        elif L == "variable":
            s = v.get("structure")
            c = ("variable/no sample" if s is None else "variable/complete" if s["complete"] else
                 "variable/partial" if s["explained"] > 0 else "variable/unexplained")
        else:
            c = "platform-specific"
        cat.setdefault(c, []).append(k)
    print(f"classes: {len(rows)}   collect {t_collect:.0f}s, analyse {t_analyse:.0f}s")
    print("totals:", result["_meta"]["totals"])
    for c in sorted(cat):
        inst = sum(rows[k]["instances"] for k in cat[c])
        print(f"  {c:30} {len(cat[c]):5} classes {inst:9} instances")
    blocked = {}
    for v in rows.values():
        for op in v.get("structure", {}).get("program", []):
            if op["op"] == "rest" and op.get("blocked_on"):
                blocked[op["blocked_on"]] = blocked.get(op["blocked_on"], 0) + 1
    if blocked:
        top = sorted(blocked.items(), key=lambda t: -t[1])[:8]
        print("  partial programs blocked on inline class:", ", ".join(f"{k} x{n}" for k, n in top))
    print(f"{'class':12} {'name':28} {'n':>7} {'len':>12} {'amb':>5} {'maj':>5} {'diff':>5} {'expl':>5} conf")
    for k, v in sorted(rows.items(), key=lambda t: -t[1]["instances"])[:30]:
        bl = v.get("body_len", "-")
        bl = f"{bl[0]}-{bl[1]}" if isinstance(bl, list) else str(bl)
        s = v.get("structure", {})
        print(f"{k:12} {str(v.get('name') or '')[:28]:28} {v['instances']:7} {bl:>12} "
              f"{v.get('ambiguous', '-'):>5} {v.get('majority', '-'):>5} {v.get('differs', '-'):>5} "
              f"{s.get('explained', '-'):>5} {v.get('confidence', '-')}")


if __name__ == "__main__":
    main(sys.argv[1:])
