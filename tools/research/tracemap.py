"""Build per-object byte-swap maps (Xbox 360 -> PC) from a runtime deserializer trace.

The recompiled 360 game records every load its object deserializer makes (see
research/recomp/src/serial_trace.cpp).  Records are 16 bytes, little-endian:
  u8 type, u8 width, u16 aux, u32 a, u32 b, u32 c
  1 OBJ_BEGIN  a=object id, b=body size, c=header class id
  2 OBJ_END    a=object id, b=bytes filled, c=final read offset
  3 LOAD       width, a=body offset, b=first 4 raw bytes at the address, c=guest function
  4 ARRAY      width=scalar size, aux=components, a=body offset, b=count, c=caller
  5 NEST_BEGIN / 6 NEST_END  nested object extents; ignored here (see tools/research/nestmap.py)

For every traced object a width map over its body (body = last bodySize bytes of
the forge object; offsets are body relative) is built, in trace order, first
reader wins:
  - LOAD width 1/2/4 gives that width; ARRAY gives scalar*comps*count bytes of
    element width = scalar.
  - Loads made by bulk copiers (memcpy, refill; always sub_82ADEF58, sub_829E2AE0,
    sub_829EA450, sub_829E2B70) are ignored.  Further copiers are detected
    automatically: a function whose 8/16-wide loads (lvx, ld, ...) mostly hit
    bytes that the real parser reads again (narrow loads or ARRAY) is a copier.
    Bytes only copiers touched are kept apart ("copier_only").
  - Width 16 ('v16') and 8 ('q8') loads from other functions are resolved to
    4/2/1/8 units from the swapinfer map of the class, else from the PC object
    with the same id (reverse(360) == PC test per unit), else default to 4.
  - Every LOAD carries the first 4 raw bytes at the address; they are compared
    with the forge body as a built-in validation.

Outputs in --out-dir:
  objmap.jsonl   one line per complete traced object:
                 {"id", "c" class, "n" body size, "m" [w,count,...], "u" bytes never
                 read, "dlc":1 for objects found in the DLC forges}
                 m is a flat run-length list: w in 1,2,4,8 = count units of that
                 width; w=0 = count bytes never read (copy); w=255 = count bytes
                 read only by bulk copiers (width unknown, copy)
  classes.json   per class summary (objects, fixed/uniform map, uncovered bytes,
                 agreement with swapinfer, --apply-check result)
  report.json    global statistics (copiers, validation, resolution, uncovered)

--apply-check applies each map to the 360 body and compares with the PC body of
the same id byte for byte.

Usage: python tools/research/tracemap.py TRACE [TRACE ...] --out-dir DIR
           [--swapmap swapmap.json] [--apply-check]
"""
from __future__ import annotations

import argparse
import array
import concurrent.futures as cf
import glob
import hashlib
import itertools
import json
import mmap
import operator
import os
import re
import struct
import sys
import time
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile
import forge
import swapinfer

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
X360_DIR = os.path.join(ROOT, "assets", "base")
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")
PC_DIR = swapinfer.PC_DIR

REC = struct.Struct("<BBHIII")
PACK4 = struct.Struct("<I").pack
KNOWN_COPIERS = {0x82ADEF58, 0x829E2AE0, 0x829EA450, 0x829E2B70}
COPIER_MIN_BYTES = 4096     # wide bytes a function needs before it is judged
COPIER_MIN_DUP = 0.5        # share of its wide bytes read again by the parser
COPIED = 255                # map code: bytes read only by copiers
BLOB = 254                  # map code: opaque blob (ARRAY call site that is not swapped by its scalar)
ONES = b"\x01" * 4096
NZ = bytes([0] + [1] * 255)
IS2 = bytes([0, 0, 1] + [0] * 253)
INV = bytes([1] + [0] * 255)
ARR_CODE = {2: "H", 4: "I", 8: "Q"}


def log(msg):
    print(msg, file=sys.stderr, flush=True)


def ones(k):
    return ONES[:k] if k <= 4096 else b"\x01" * k


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def records(mm, limit=None, chunk=1 << 16):
    n = len(mm) // 16
    if limit is not None:
        n = min(n, limit)
    for s in range(0, n, chunk):
        yield mm[s * 16:min(n, s + chunk) * 16]


def open_trace(path):
    fh = open(path, "rb")
    if os.fstat(fh.fileno()).st_size == 0:
        return fh, b""
    return fh, mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)


# ---------------------------------------------------------------- pass 1

def flush_scan(nar, wid, maxend, wide):
    cov = bytearray(maxend + 1)
    for a, l in nar:
        cov[a:a + l] = ones(l)
    for c, a, w in wid:
        e = wide[c]
        e[0] += w
        e[1] += sum(cov[a:a + w])


def scan(paths, limit):
    """Pass 1: object ids/sizes and per-function statistics."""
    fn_loads = Counter()
    wide = defaultdict(lambda: [0, 0])   # fn -> [wide bytes, wide bytes re-read by the parser]
    objs = {}                            # id -> [size, header class, occurrences, ended]
    nar, wid, maxend, cur = [], [], 0, None
    total = 0
    for path in paths:
        fh, mm = open_trace(path)
        for chunk in records(mm, limit):
            for t, w, aux, a, b, c in REC.iter_unpack(chunk):
                total += 1
                if t == 3:
                    fn_loads[c] += 1
                    if w >= 8:
                        wid.append((c, a, w))
                    elif c not in KNOWN_COPIERS:
                        nar.append((a, w))
                    if a + w > maxend:
                        maxend = a + w
                elif t == 4:
                    ln = w * (aux or 1) * b
                    nar.append((a, ln))
                    if a + ln > maxend:
                        maxend = a + ln
                elif t == 1:
                    if cur is not None:
                        flush_scan(nar, wid, maxend, wide)
                    nar, wid, maxend = [], [], 0
                    o = objs.setdefault(a, [b, c, 0, 0])
                    o[2] += 1
                    cur = a
                elif t == 2 and cur == a:
                    objs[a][3] += 1
                    flush_scan(nar, wid, maxend, wide)
                    nar, wid, maxend, cur = [], [], 0, None
        if hasattr(mm, "close"):
            mm.close()
        fh.close()
    return fn_loads, wide, objs, total


def pick_copiers(fn_loads, wide):
    info, auto = {}, set()
    for c, (wb, dup) in wide.items():
        frac = dup / wb if wb else 0.0
        info[c] = {"loads": fn_loads[c], "wide_bytes": wb, "reread": round(frac, 3)}
        if wb >= COPIER_MIN_BYTES and frac >= COPIER_MIN_DUP:
            auto.add(c)
    return KNOWN_COPIERS | auto, auto, info


# ---------------------------------------------------------------- forges

def _load_forge(task):
    path, endian, need, keep_ids = task
    out, ids, parsed, errors = {}, [], 0, 0
    fg = forge.Forge.open(path)
    for ent in fg.entries:
        try:
            raw = fg.read(ent)
            if raw[:8] != b"FILEDATA":
                continue
            df = datafile.DataFile.parse(raw)
        except Exception:
            errors += 1
            continue
        parsed += 1
        for oid, obj in df.objects:
            if keep_ids:
                ids.append(oid)
            if oid in need and len(obj) >= 8:
                bs = struct.unpack_from(endian + "I", obj, 4)[0]
                if bs <= len(obj):
                    out.setdefault(oid, []).append((ent.name, obj[len(obj) - bs:]))
    return path, out, ids, parsed, errors


def forge_list(d):
    return sorted(p for p in glob.glob(os.path.join(d, "Data*.forge")) if "StreamedSounds" not in p)


def load_forges(x360_dir, dlc_dir, pc_dir, need, jobs, want_pc):
    tasks = []
    for p in forge_list(x360_dir):
        if os.path.basename(p).startswith("Data360"):
            tasks.append((p, ">", need, False, "base"))
    for p in forge_list(dlc_dir):
        if os.path.basename(p).startswith("Data360"):
            tasks.append((p, ">", need, True, "dlc"))
    if want_pc:
        for p in forge_list(pc_dir):
            if os.path.basename(p).startswith("DataPC"):
                tasks.append((p, "<", need, False, "pc"))
    tasks.sort(key=lambda t: -os.path.getsize(t[0]))
    bodies, pcs, dlc_ids, stat = defaultdict(list), defaultdict(list), set(), Counter()
    with cf.ProcessPoolExecutor(max_workers=jobs) as ex:
        futs = {ex.submit(_load_forge, (p, e, n, k)): (p, side) for p, e, n, k, side in tasks}
        for f in cf.as_completed(futs):
            p, side = futs[f]
            _, out, ids, parsed, errors = f.result()
            stat[side + "_entries"] += parsed
            stat[side + "_errors"] += errors
            if side == "dlc":
                dlc_ids.update(ids)
            dst = pcs if side == "pc" else bodies
            for oid, lst in out.items():
                for name, body in lst:
                    dst[oid].append((side, name, body))
            log(f"  {os.path.basename(p)}: {parsed} entries, {len(out)} wanted objects")
    return bodies, pcs, dlc_ids, stat


# ---------------------------------------------------------------- swapinfer programs

U64_READER = 0x829E8458
NAME_READER = 0x8217EDD8


class SwapProgs:
    """Walks swapinfer programs over a big-endian body -> (widths, covered) bytearrays."""

    def __init__(self, path):
        self.progs, self._pat = {}, {}
        if not path or not os.path.exists(path):
            return
        with open(path) as fh:
            d = json.load(fh)
        for k, r in d.items():
            if k in ("_meta", "extra"):
                continue
            try:
                cid = int(k, 16)
            except ValueError:
                continue
            if r.get("length") == "fixed" and "map" in r:
                self.progs[cid] = [{"op": "fixed", "len": r["len"], "map": r["map"]}]
            elif r.get("structure"):
                self.progs[cid] = r["structure"]["program"]

    @staticmethod
    def _apply(sw, sc, pos, rle, n):
        p = pos
        for w, k in rle:
            if w <= 0:
                p += k
                continue
            if p + w * k > n:
                k = (n - p) // w
                if k <= 0:
                    return
            tot = w * k
            sw[p:p + tot:w] = bytes([w]) * k
            sc[p:p + tot] = ones(tot)
            p += tot

    def _pattern(self, op):
        key = id(op)
        if key not in self._pat:
            s = op["stride"]
            pat, cov = bytearray(s), bytearray(s)
            self._apply(pat, cov, 0, op["elem"]["map"], s)
            self._pat[key] = (bytes(pat), bytes(cov))
        return self._pat[key]

    def widths(self, body):
        if len(body) < 8:
            return None
        ops = self.progs.get(be32(body, 4))
        if ops is None:
            return None
        n = len(body)
        sw, sc = bytearray(n), bytearray(n)
        self._walk(ops, body, 0, sw, sc, n, 0)
        return sw, sc

    def _walk(self, ops, body, pos, sw, sc, n, depth):
        if depth > 16:
            return None
        for op in ops:
            k = op["op"]
            if k == "fixed":
                self._apply(sw, sc, pos, op["map"], n)
                pos += op["len"]
            elif k == "array":
                if pos < 4 or pos > n:
                    return None
                cnt, stride = be32(body, pos - 4), op["stride"]
                pat, cov = self._pattern(op)
                tot = cnt * stride
                if pos + tot > n:
                    return None
                if tot:
                    sw[pos:pos + tot] = pat * cnt
                    sc[pos:pos + tot] = cov * cnt
                pos += tot
            elif k == "objects":
                if pos < 4 or pos > n:
                    return None
                cnt = be32(body, pos - 4)
                if cnt > n:
                    return None
                for _ in range(cnt):
                    pos = self._inline(body, pos + op["prefix"], sw, sc, n, depth)
                    if pos is None:
                        return None
            elif k == "object":
                pos = self._inline(body, pos, sw, sc, n, depth)
            else:
                return None
            if pos is None or pos > n:
                return None
        return pos

    def _inline(self, body, pos, sw, sc, n, depth):
        if pos + 8 > n:
            return None
        ops = self.progs.get(be32(body, pos + 4))
        if ops is None:
            return None
        return self._walk(ops, body, pos, sw, sc, n, depth + 1)


def sw_units(sw, a, ln):
    p, end, out = a, a + ln, []
    while p < end:
        w = sw[p]
        if not w or p + w > end:
            return None
        out.append((p, w))
        p += w
    return out


def pc_units(body, pc, a, ln):
    p, end, out = a, a + ln, []
    while p < end:
        for w in (4, 8, 2, 1):
            if p + w <= end and body[p:p + w][::-1] == pc[p:p + w]:
                out.append((p, w))
                p += w
                break
        else:
            return None
    return out


# ---------------------------------------------------------------- per object state

class Obj:
    __slots__ = ("id", "n", "cls", "hdr_cls", "body", "pc", "pc_note", "src", "dlc", "W", "C", "K",
                 "occ", "ended", "fin", "filled", "conf", "dup", "oob", "bad_arr", "res", "agree",
                 "defaulted", "sw", "arrs", "tw", "lastld")

    def __init__(self, oid, n, hdr_cls):
        self.id, self.n, self.hdr_cls = oid, n, hdr_cls
        self.cls, self.body, self.pc, self.pc_note, self.src, self.dlc = hdr_cls, None, None, "none", "", False
        self.W, self.C, self.K = bytearray(n), bytearray(n), bytearray(n)
        self.occ = self.ended = self.fin = self.filled = 0
        self.conf = self.dup = self.oob = self.bad_arr = self.defaulted = 0
        self.res = Counter()
        self.agree = [0, 0]
        self.sw = None
        self.arrs = []
        self.tw = None
        self.lastld = None


def add(st, a, w):
    if a + w > st.n:
        st.oob += 1
        return
    C = st.C
    if C.find(1, a, a + w) < 0:
        st.W[a] = w
        C[a:a + w] = ONES[:w]
    elif st.W[a] == w:
        st.dup += 1
    else:
        st.conf += 1


def add_array(st, a, w, comps, count, caller):
    if w not in (1, 2, 4, 8):
        st.bad_arr += 1
        return
    k = (comps or 1) * count
    if k == 0:
        return
    if a + k * w > st.n:
        st.oob += 1
        k = (st.n - a) // w
        if k <= 0:
            return
    tot = k * w
    st.arrs.append((caller, w, comps or 1, a, k))
    if st.C.find(1, a, a + tot) < 0:
        st.W[a:a + tot:w] = bytes([w]) * k
        st.C[a:a + tot] = ones(tot)
    else:
        for i in range(k):
            add(st, a + i * w, w)


class Pass2:
    def __init__(self, bodies, pcs, dlc_ids, swp, copiers, val_every=0xFF):
        self.bodies, self.pcs, self.dlc_ids, self.swp, self.copiers = bodies, pcs, dlc_ids, swp, copiers
        self.objs = {}
        self.c = Counter()
        self.val_bad_fn = Counter()
        self.val_bad_examples = []

    def new_obj(self, oid, n, hdr_cls):
        st = Obj(oid, n, hdr_cls)
        st.dlc = oid in self.dlc_ids
        cands = [x for x in self.bodies.get(oid, ()) if len(x[2]) == n]
        if not cands:
            self.c["no_body" if oid not in self.bodies else "body_size_mismatch"] += 1
        else:
            cands.sort(key=lambda x: (x[0] != ("dlc" if st.dlc else "base")))
            if len({x[2] for x in cands}) > 1:
                self.c["ambiguous_body"] += 1
                self.c["ambiguous:" + ("dlc" if st.dlc else "base") + ":" + "+".join(
                    sorted({x[0] for x in cands}))] += 1
            st.src, _, st.body = cands[0][0], cands[0][1], cands[0][2]
            st.cls = be32(st.body, 4) if n >= 8 else hdr_cls
            pcs = self.pcs.get(oid, ())
            if not pcs:
                st.pc_note = "none"
            else:
                m = [x for x in pcs if len(x[2]) == n and x[2][4:8][::-1] == st.body[4:8]]
                if not m:
                    st.pc_note = "len_differs"
                else:
                    m.sort(key=lambda x: x[1] != cands[0][1])
                    st.pc, st.pc_note = m[0][2], "ok"
        return st

    def sw_of(self, st):
        if st.sw is None:
            st.sw = (self.swp.widths(st.body) if st.body is not None else None) or False
        return st.sw

    def wide(self, st, a, ln, fn=0):
        if ln == 8 and fn == U64_READER:
            # Dyn-prop stream: [u32 name via 8217EDD8][u64 type word via 829E8458][value].  The type word is one BE
            # u64 (the PC reads it as one LE u64); values of type 8/9 are u64/double.  Other u64-reader loads
            # (type 11 = two floats) fall through to the usual resolution.
            unit8 = False
            if st.tw is not None and st.tw[0] == a:
                unit8 = st.tw[1] in (8, 9)
                st.tw = None
            elif st.lastld == (a - 4, 4, NAME_READER) and st.body is not None and a + 8 <= st.n:
                unit8 = True
                st.tw = (a + 8, (int.from_bytes(st.body[a:a + 8], "big") >> 48) & 0x3F)
            if unit8:
                if a + ln > st.n:
                    st.oob += 1
                    return
                st.res["q8:u64reader"] += 1
                add(st, a, 8)
                return
        kind = "v16" if ln == 16 else "q8"
        units = src = None
        sw = self.sw_of(st) if st.body is not None else False
        if sw:
            units = sw_units(sw[0], a, ln)
        pcu = pc_units(st.body, st.pc, a, ln) if st.pc is not None else None
        if units is not None and pcu is not None:
            st.agree[0 if units == pcu else 1] += 1
        if units is not None:
            src = "swapinfer"
        elif pcu is not None:
            units, src = pcu, "pc"
        else:
            units, src = [(a + i, 4) for i in range(0, ln, 4)], "default"
            st.defaulted += ln
        st.res[kind + ":" + src] += 1
        for p, w in units:
            add(st, p, w)

    def run(self, paths, limit):
        copiers, cnt, objs = self.copiers, self.c, self.objs
        cur = None
        kstart = kend = 0
        val_ok = val_bad = 0
        vbad = self.val_bad_fn
        for path in paths:
            fh, mm = open_trace(path)
            for chunk in records(mm, limit):
                for t, w, aux, a, b, fnaddr in REC.iter_unpack(chunk):
                    if t == 3:
                        if cur is None:
                            continue
                        body = cur.body
                        if fnaddr in copiers:
                            if a == kend:
                                kend = a + w
                            else:
                                if kend > kstart:
                                    cur.K[kstart:kend] = ones(min(kend, cur.n) - kstart) if kstart < cur.n else b""
                                kstart, kend = a, a + w
                            continue
                        if body is not None:
                            k = 4 if w > 4 else w
                            if body[a:a + k] != PACK4(b)[:k] and a + k <= cur.n:
                                val_bad += 1
                                vbad[fnaddr] += 1
                                if len(self.val_bad_examples) < 5:
                                    self.val_bad_examples.append((cur.id, a, w, fnaddr, b, body[a:a + 4].hex()))
                            else:
                                val_ok += 1
                        if w <= 4:
                            add(cur, a, w)
                        elif w == 8 or w == 16:
                            self.wide(cur, a, w, fnaddr)
                        cur.lastld = (a, w, fnaddr)
                    elif t == 4:
                        if cur is not None:
                            add_array(cur, a, w, aux, b, fnaddr)
                    elif t == 1:
                        if cur is not None:
                            self._close(cur, kstart, kend)
                        cur = objs.get(a)
                        if cur is None:
                            cur = objs[a] = self.new_obj(a, b, fnaddr)
                        elif cur.n != b:
                            cnt["size_conflict_occurrence"] += 1
                            cur = None
                            continue
                        cur.occ += 1
                        kstart = kend = 0
                    elif t == 2:
                        if cur is not None and cur.id == a:
                            cur.ended += 1
                            cur.fin = max(cur.fin, fnaddr)
                            cur.filled = max(cur.filled, b)
                            self._close(cur, kstart, kend)
                            cur = None
            if hasattr(mm, "close"):
                mm.close()
            fh.close()
        if cur is not None:
            self._close(cur, kstart, kend)
        cnt["val_ok"], cnt["val_bad"] = val_ok, val_bad

    def resolve_copied(self, st):
        """Bytes only bulk copiers touched: give them units from swapinfer, else from the PC body.
        What neither resolves stays 'copier_only' (code 255, copy)."""
        n = st.n
        if st.body is None or n == 0:
            return
        unc = int.from_bytes(st.C.translate(INV), "big") & int.from_bytes(st.K.translate(NZ), "big")
        sw = None
        for m in re.finditer(rb"\x01+", unc.to_bytes(n, "big")):
            p, e = m.start(), m.end()
            while p < e:
                w = 0
                lab = "blob" if st.K[p] == 2 else "copied"
                if sw is None:
                    sw = self.sw_of(st)
                if sw and sw[0][p] and p + sw[0][p] <= e:
                    w, src = sw[0][p], "swapinfer"
                elif st.pc is not None:
                    for x in (4, 8, 2, 1):
                        if p + x <= e and st.body[p:p + x][::-1] == st.pc[p:p + x]:
                            w, src = x, "pc"
                            break
                if w:
                    add(st, p, w)
                    st.res[lab + ":" + src] += w
                    p += w
                else:   # value differs between platforms: skip to the next 4-aligned unit
                    step = min(4 - (p & 3), e - p)
                    st.res[lab + ":unresolved"] += step
                    p += step

    @staticmethod
    def _close(st, kstart, kend):
        if kend > kstart and kstart < st.n:
            st.K[kstart:min(kend, st.n)] = ones(min(kend, st.n) - kstart)
        st.sw = None


# ---------------------------------------------------------------- map encoding and analysis

def encode(st):
    """Flat run-length list [w, count, ...] (see module docstring)."""
    n = st.n
    if n == 0:
        return []
    W, C = st.W, st.C
    unc = int.from_bytes(C.translate(INV), "big")
    cop = int.from_bytes(st.K.translate(NZ), "big") & unc
    blob = int.from_bytes(st.K.translate(IS2), "big") & unc
    wx = (int.from_bytes(W, "big") | ((cop & ~blob) * COPIED) | (blob * BLOB)).to_bytes(n, "big")
    keep = (int.from_bytes(W.translate(NZ), "big") | unc).to_bytes(n, "big")
    x = bytes(itertools.compress(wx, keep))
    out = []
    for m in re.finditer(rb"(.)\1*", x, re.S):
        out += [m.group(1)[0], m.end() - m.start()]
    return out


def runs_of(m):
    return [(m[i], m[i + 1]) for i in range(0, len(m), 2)]


def apply_map(body, m):
    out, p = bytearray(), 0
    for w, k in runs_of(m):
        if w in ARR_CODE:
            a = array.array(ARR_CODE[w])
            a.frombytes(body[p:p + w * k])
            a.byteswap()
            out += a.tobytes()
            p += w * k
        else:
            out += body[p:p + k]
            p += k
    return bytes(out)


def classify_uncovered(st):
    """-> Counter of never-read byte categories for one object."""
    n, cat = st.n, Counter()
    if n == 0:
        return cat
    unc = int.from_bytes(st.C.translate(INV), "big")
    kk = int.from_bytes(st.K.translate(NZ), "big")
    bl = int.from_bytes(st.K.translate(IS2), "big")
    cat["blob_unresolved"] = (unc & bl).to_bytes(n, "big").count(1)
    cat["copier_only"] = (unc & kk & ~bl).to_bytes(n, "big").count(1)
    kk |= bl
    never = (unc & ~kk).to_bytes(n, "big")
    fin = st.fin
    for m in re.finditer(rb"\x01+", never):
        s, e = m.start(), m.end()
        if e > fin:
            t0 = max(s, fin)
            seg = st.body[t0:e] if st.body is not None else None
            cat["tail_zero" if seg is not None and not any(seg) else "tail_data"] += e - t0
            e = t0
        if e > s:
            seg = st.body[s:e] if st.body is not None else None
            if seg is not None and not any(seg):
                cat["gap_pad" if e - s <= 3 else "gap_zero"] += e - s
            else:
                cat["gap_data"] += e - s
    return cat


def agreement(st, sw, ex):
    SW, SC = sw
    n, W = st.n, st.W
    eqc = sum(map(operator.eq, W, SW))
    orz = bytes(map(operator.or_, W, SW)).count(0)
    match = eqc - orz
    nzw, nzs = n - W.count(0), n - SW.count(0)
    both = nzw + nzs - (n - orz)
    mism = both - match
    unc = int.from_bytes(st.C.translate(INV), "big")
    sw_only = (unc & int.from_bytes(SC, "big")).to_bytes(n, "big").count(1)
    if mism and len(ex) < 3:
        for p in itertools.compress(range(n), W):
            if SW[p] and SW[p] != W[p]:
                ex.append({"id": f"{st.id:08x}", "off": p, "trace": W[p], "swapinfer": SW[p]})
                break
    return match, mism, nzw - both, sw_only


def sig_of(st):
    h = hashlib.blake2b(digest_size=8)
    h.update(bytes(st.W))
    h.update(bytes(st.C))
    return h.digest()


def merge_class(sts):
    """Union of the maps of all objects of a fixed-length class -> (map, conflicts, coverage)."""
    n = sts[0].n
    W, C, conf = bytearray(sts[0].W), bytearray(sts[0].C), 0
    for st in sts[1:]:
        for p in itertools.compress(range(n), st.W):
            w = st.W[p]
            if C.find(1, p, p + w) < 0:
                W[p] = w
                C[p:p + w] = ones(w)
            elif W[p] != w:
                conf += 1
    tmp = Obj.__new__(Obj)
    tmp.n, tmp.W, tmp.C, tmp.K = n, W, C, bytearray(n)
    return encode(tmp), conf, 1 - C.count(0) / n if n else 1.0


def array_stats(objs):
    """Per ARRAY call site (caller, scalar, comps): do the regions, swapped by their scalar,
    equal the PC body?  Call sites that read opaque blobs (structured data that the deserializer
    only copies) show up as keys that mostly fail."""
    st_ = defaultdict(lambda: [0, 0, 0, 0])   # regions, regions ok, bytes, bytes ok
    for st in objs.values():
        if not st.ended or st.pc is None or st.body is None:
            continue
        for caller, w, comps, a, k in st.arrs:
            tot = k * w
            if w in ARR_CODE:
                ar = array.array(ARR_CODE[w])
                ar.frombytes(st.body[a:a + tot])
                ar.byteswap()
                sw = ar.tobytes()
            else:
                sw = st.body[a:a + tot]
            e = st_[(caller, w, comps)]
            e[0] += 1
            e[2] += tot
            if sw == st.pc[a:a + tot]:
                e[1] += 1
                e[3] += tot
    return st_


def analyse(p2, swp, apply_check, out_dir, names):
    objs = p2.objs
    cls = defaultdict(lambda: {
        "objects": 0, "dlc": 0, "base": 0, "lens": Counter(), "sigs": Counter(), "bytes": 0,
        "unc": Counter(), "wide": Counter(), "conf": 0, "dup": 0, "oob": 0,
        "sp": Counter(), "sp_ex": [], "ap": Counter(), "ap_cat": Counter(), "ap_ex": [], "ids": []})
    glob_unc, glob_res = Counter(), Counter()
    incomplete = partial = 0
    astats = array_stats(objs)
    suspects = {k for k, v in astats.items() if v[0] >= 3 and v[1] / v[0] < 0.5}
    with open(os.path.join(out_dir, "array_sites.json"), "w") as fh:
        json.dump({f"{c:08x}/s{w}x{n}": v for (c, w, n), v in sorted(astats.items(), key=lambda kv: -kv[1][2])}, fh)
    f = open(os.path.join(out_dir, "objmap.jsonl"), "w")
    agree_pc = [0, 0]
    for oid in sorted(objs):
        st = objs[oid]
        if not st.ended:
            incomplete += 1
            continue
        if st.filled < st.n:
            partial += 1
        for caller, w, comps, a, kk_ in st.arrs:
            if (caller, w, comps) in suspects:
                tot = min(kk_ * w, st.n - a)
                st.W[a:a + tot] = bytes(tot)
                st.C[a:a + tot] = bytes(tot)
                st.K[a:a + tot] = b"\x02" * tot
        p2.resolve_copied(st)
        st.sw = None
        m = encode(st)
        k = cls[st.cls]
        k["objects"] += 1
        k["dlc" if st.dlc else "base"] += 1
        k["lens"][st.n] += 1
        k["bytes"] += st.n
        k["sigs"][sig_of(st)] += 1
        k["ids"].append(st)
        k["conf"] += st.conf
        k["dup"] += st.dup
        k["oob"] += st.oob
        k["wide"].update(st.res)
        glob_res.update(st.res)
        agree_pc[0] += st.agree[0]
        agree_pc[1] += st.agree[1]
        unc = classify_uncovered(st)
        k["unc"].update(unc)
        glob_unc.update(unc)
        glob_unc["total_bytes"] += st.n
        uncovered = st.C.count(0)
        rec = {"id": oid, "c": f"0x{st.cls:08x}", "n": st.n, "m": m, "u": uncovered}
        if st.dlc:
            rec["dlc"] = 1
        f.write(json.dumps(rec, separators=(",", ":")) + "\n")
        # agreement with swapinfer
        if st.body is not None:
            sw = swp.widths(st.body)
            if sw is not None:
                ma, mi, tonly, sonly = agreement(st, sw, k["sp_ex"])
                k["sp"].update(match=ma, mismatch=mi, trace_only=tonly, swapinfer_only_bytes=sonly)
                k["sp"]["objects"] += 1
        # apply check
        if apply_check and st.body is not None:
            ap = k["ap"]
            if st.pc is None:
                ap["no_pc" if st.pc_note == "none" else "pc_len_differs"] += 1
            else:
                ap["pairs"] += 1
                out = apply_map(st.body, m)
                if out == st.pc:
                    ap["match"] += 1
                    ap["bytes_ok"] += st.n
                else:
                    diffs = list(itertools.compress(range(st.n), map(operator.ne, out, st.pc)))
                    ap["bytes_ok"] += st.n - len(diffs)
                    ap["bytes_bad"] += len(diffs)
                    before = sum(k["ap_cat"][x] for x in k["ap_cat"] if "_is_w" in x)
                    for p in diffs[:2000]:
                        if not st.C[p]:
                            ck = "uncovered_copier" if st.K[p] else "uncovered"
                        else:
                            s = p
                            while not st.W[s]:
                                s -= 1
                            ck = f"unit{st.W[s]}"
                            for x in (4, 2, 8, 1):
                                if s + x <= st.n and x != st.W[s] and st.body[s:s + x][::-1] == st.pc[s:s + x]:
                                    ck += f"_is_w{x}"
                                    break
                            else:
                                ck += "_value"
                        k["ap_cat"][ck] += 1
                    after = sum(k["ap_cat"][x] for x in k["ap_cat"] if "_is_w" in x)
                    ap["map_suspect" if after > before else "value_only"] += 1
                    if len(k["ap_ex"]) < 3:
                        p = diffs[0]
                        k["ap_ex"].append({"id": f"{st.id:08x}", "off": p, "diff_bytes": len(diffs),
                                           "x360": st.body[p:p + 8].hex(), "pc": st.pc[p:p + 8].hex(),
                                           "mapped": out[p:p + 8].hex()})
    f.close()
    classes = {}
    for cid, k in sorted(cls.items(), key=lambda kv: -kv[1]["objects"]):
        sts = k.pop("ids")
        lens = k.pop("lens")
        sigs = k.pop("sigs")
        e = {"name": names.get(cid), "objects": k["objects"], "dlc": k["dlc"], "base": k["base"],
             "body_len": [min(lens), max(lens)], "distinct_lens": len(lens),
             "fixed_len": next(iter(lens)) if len(lens) == 1 else None,
             "uniform": len(sigs) == 1, "distinct_maps": len(sigs), "body_bytes": k["bytes"],
             "uncovered": dict(k["unc"]), "wide_resolution": dict(k["wide"]),
             "first_wins_conflicts": k["conf"], "duplicate_reads": k["dup"], "out_of_range": k["oob"]}
        if len(lens) == 1 and lens and next(iter(lens)) <= 65536:
            if len(sigs) == 1:
                e["map"] = encode(sts[0])
            else:
                mm_, conf, cov = merge_class(sts[:3000])
                e["merged_map"], e["merged_conflicts"], e["merged_coverage"] = mm_, conf, round(cov, 4)
        sp = k["sp"]
        if not sp:
            e["swapinfer"] = {"status": "only_trace" if cid not in swp.progs else "no_overlap"}
        else:
            st_ = "match" if sp["mismatch"] == 0 else "mismatch"
            e["swapinfer"] = {"status": st_, **{a: sp[a] for a in ("objects", "match", "mismatch", "trace_only",
                                                                    "swapinfer_only_bytes")}}
            if k["sp_ex"]:
                e["swapinfer"]["examples"] = k["sp_ex"]
        if apply_check:
            ap = k["ap"]
            e["apply_check"] = {**dict(ap), "mismatch_by_region": dict(k["ap_cat"]), "examples": k["ap_ex"]}
        classes[f"0x{cid:08x}"] = e
    with open(os.path.join(out_dir, "classes.json"), "w") as fh:
        json.dump(classes, fh, indent=1)
    return classes, glob_unc, glob_res, agree_pc, incomplete, partial, {f'{c:08x}/s{w}x{n}': astats[(c, w, n)] for c, w, n in suspects}


# ---------------------------------------------------------------- main

def f32(b):
    return struct.unpack("<f", b)[0]


def diff_report(p2, want, names, examples=2):
    """Where and how converted 360 bodies differ from PC bodies for one class."""
    byname = {v: k for k, v in names.items()}
    cid = int(want, 16) if want.lower().startswith("0x") else byname.get(want)
    fails, total = [], 0
    for st in p2.objs.values():
        if st.cls != cid or not st.ended or st.pc is None or st.body is None:
            continue
        total += 1
        p2.resolve_copied(st)
        out = apply_map(st.body, encode(st))
        if out != st.pc:
            units = set()
            for p in itertools.compress(range(st.n), map(operator.ne, out, st.pc)):
                q = p
                while q > 0 and not st.W[q] and st.C[q]:
                    q -= 1
                units.add((q, st.W[q] or 1))
            fails.append((st, out, sorted(units)))
    print(f"== {want} ({names.get(cid)}): {len(fails)} of {total} objects with PC differ")
    if not fails:
        return
    offs = Counter(u[0] for _, _, us in fails for u in us)
    per_obj = Counter(len(us) for _, _, us in fails)
    print(f"  distinct diff offsets {len(offs)}; top (offset: objects/{len(fails)}):",
          ", ".join(f"{o}:{n}" for o, n in offs.most_common(8)))
    print(f"  diff units per failing object: {dict(sorted(per_obj.items())[:8])}")
    cat = Counter()
    for st, out, us in fails:
        for o, w in us:
            if w != 4:
                cat[f"w{w}"] += 1
                continue
            x, y = f32(out[o:o + 4]), f32(st.pc[o:o + 4])
            ex = lambda v: (struct.unpack("<I", struct.pack("<f", v))[0] >> 23) & 255   # noqa: E731
            if x != x or y != y or ex(x) in (0, 255) or ex(y) in (0, 255):
                cat["garbage(nan/inf/denormal)"] += 1
            elif abs(x - y) <= 1e-5 * max(abs(x), abs(y)):
                cat["tiny float diff (<=1e-5 rel)"] += 1
            elif abs(x - y) <= 1e-2 * max(abs(x), abs(y)):
                cat["small float diff (<=1e-2 rel)"] += 1
            elif abs(x) > 1e15 or abs(y) > 1e15 or (abs(x) < 1e-15 and x) or (abs(y) < 1e-15 and y):
                cat["garbage(extreme exponent)"] += 1
            else:
                cat["different float value"] += 1
    print("  unit categories:", dict(cat))
    for st, out, us in fails[:examples]:
        print(f"  object {st.id:08x} ({len(us)} diff units)")
        for o, w in us[:14]:
            a, b = out[o:o + w], st.pc[o:o + w]
            fl = f"  float {f32(a):.6g} vs {f32(b):.6g}" if w == 4 else ""
            print(f"    @{o} w{w}: conv {a.hex()} pc {b.hex()}{fl}")


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("traces", nargs="+")
    ap.add_argument("--out-dir", required=True)
    ap.add_argument("--swapmap", default=swapinfer.DEFAULT_OUT)
    ap.add_argument("--apply-check", action="store_true")
    ap.add_argument("--x360-dir", default=X360_DIR)
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--no-pc", action="store_true", help="do not load PC forges (no PC resolution / apply-check)")
    ap.add_argument("--exe", default=os.path.join(PC_DIR, "PrinceOfPersia_Launcher.exe"),
                    help="PC executable scanned for class names (CRC32)")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) - 2)))
    ap.add_argument("--diff", action="append", metavar="CLASS",
                    help="print the apply-check diff report for a class (name or 0xid, repeatable)")
    ap.add_argument("--limit", type=int, help="debug: only the first N records of each trace")
    args = ap.parse_args(argv)
    os.makedirs(args.out_dir, exist_ok=True)
    t0 = time.time()

    log("pass 1: scanning traces")
    fn_loads, wide, tobjs, total = scan(args.traces, args.limit)
    copiers, auto, finfo = pick_copiers(fn_loads, wide)
    log(f"  {total} records, {len(tobjs)} objects, {time.time() - t0:.0f}s")

    log("loading forges")
    bodies, pcs, dlc_ids, fstat = load_forges(args.x360_dir, args.dlc_dir, args.pc_dir, frozenset(tobjs),
                                              args.jobs, not args.no_pc)
    log(f"  done {time.time() - t0:.0f}s")

    swp = SwapProgs(args.swapmap)
    log("pass 2: building maps")
    p2 = Pass2(bodies, pcs, dlc_ids, swp, copiers)
    p2.run(args.traces, args.limit)
    log(f"  done {time.time() - t0:.0f}s")

    if args.diff:
        names0 = swapinfer.class_names(args.exe)
        for cn in args.diff:
            diff_report(p2, cn, names0)
        return
    log("analysing")
    names = swapinfer.class_names(args.exe)
    classes, gunc, gres, agree_pc, incomplete, partial, suspects = analyse(p2, swp, args.apply_check, args.out_dir, names)

    c = p2.c
    done = [o for o in p2.objs.values() if o.ended]
    n_dlc = sum(1 for o in done if o.dlc)
    unc_total = gunc.pop("total_bytes", 0)
    rep = {
        "runtime_s": round(time.time() - t0, 1), "records": total, "objects_traced": len(p2.objs),
        "objects_complete": len(done), "objects_incomplete": incomplete, "objects_partially_filled": partial,
        "dlc_objects": n_dlc, "base_objects": len(done) - n_dlc, "classes": len(classes),
        "repeat_occurrences": sum(1 for o in done if o.occ > 1),
        "copiers": {f"{a:08x}": {"origin": "known" if a in KNOWN_COPIERS else "auto",
                                  **finfo.get(a, {"loads": fn_loads[a]})} for a in sorted(copiers)},
        "wide_functions_kept": {f"{a:08x}": v for a, v in finfo.items() if a not in copiers},
        "validation": {"ok": c["val_ok"], "bad": c["val_bad"],
                       "bad_by_fn": {f"{a:08x}": n for a, n in p2.val_bad_fn.most_common(8)},
                       "examples": [list(x) for x in p2.val_bad_examples]},
        "bodies": {k: c[k] for k in c if k.startswith("ambiguous") or k in (
                                     "no_body", "body_size_mismatch", "size_conflict_occurrence")},
        "forge_stats": dict(fstat),
        "blob_call_sites": suspects, "wide_resolution": dict(gres), "swapinfer_vs_pc_wide": {"same": agree_pc[0], "differ": agree_pc[1]},
        "uncovered_bytes": dict(gunc), "body_bytes": unc_total,
        "first_wins_conflicts": sum(o.conf for o in done), "duplicate_reads": sum(o.dup for o in done),
        "out_of_range": sum(o.oob for o in done),
        "map_format": "objmap.jsonl m = flat [w,count,...]; w 1/2/4/8 = units, 0 = never read bytes, "
                      "255 = bytes read only by bulk copiers",
    }
    with open(os.path.join(args.out_dir, "report.json"), "w") as fh:
        json.dump(rep, fh, indent=1)
    summarize(rep, classes, args.apply_check)


def summarize(rep, classes, apply_check):
    print(f"runtime {rep['runtime_s']}s; {rep['records']} records")
    print(f"objects {rep['objects_complete']} complete ({rep['dlc_objects']} DLC, {rep['base_objects']} base), "
          f"{rep['objects_incomplete']} incomplete, {rep['objects_partially_filled']} partially filled; "
          f"{rep['classes']} classes; bodies {rep['bodies']}")
    print("copiers:", ", ".join(f"{a}({v['origin']})" for a, v in rep["copiers"].items()))
    v = rep["validation"]
    print(f"validation: {v['ok']} loads ok, {v['bad']} bad {v['bad_by_fn']}")
    print("wide resolution:", rep["wide_resolution"], "swapinfer vs pc:", rep["swapinfer_vs_pc_wide"])
    u = rep["uncovered_bytes"]
    tot = rep["body_bytes"] or 1
    print(f"uncovered of {tot} body bytes:", {k: f"{n} ({100 * n / tot:.2f}%)" for k, n in u.items()})
    print(f"first-wins conflicts {rep['first_wins_conflicts']}, duplicate reads {rep['duplicate_reads']}, "
          f"out of range {rep['out_of_range']}")
    st = Counter(c["swapinfer"]["status"] for c in classes.values())
    print("swapinfer agreement (classes):", dict(st))
    if apply_check:
        pairs = match = 0
        for c in classes.values():
            a = c.get("apply_check", {})
            pairs += a.get("pairs", 0)
            match += a.get("match", 0)
        vo = sum(c["apply_check"].get("value_only", 0) for c in classes.values())
        ms = sum(c["apply_check"].get("map_suspect", 0) for c in classes.values())
        print(f"apply-check: {match}/{pairs} objects match PC exactly; of the rest {vo} differ only in values "
              f"(no alternative width explains), {ms} have a width-explainable diff (map suspect)")
        worst = sorted(((c["apply_check"]["pairs"] - c["apply_check"].get("match", 0), k, c)
                        for k, c in classes.items() if c["apply_check"].get("pairs")), reverse=True)[:8]
        for bad, k, c in worst:
            a = c["apply_check"]
            print(f"  {k} {str(c['name'])[:24]:24} {a.get('match', 0)}/{a['pairs']} {a['mismatch_by_region']}")


if __name__ == "__main__":
    main(sys.argv[1:])
