"""Find the u32 fields of traced objects that hold a 360 object id whose PC id differs.

convert.py remaps such ids (convert.build_remap).  A value match alone is not
enough: generated SoundBao ids such as 0x43960000 are also common floats
(300.0).  This pass records, for every 4-byte LOAD in the trace whose value is
a remap key, the object, body offset and the guest function that read it.
Functions are then judged per class on objects that also exist on PC with the
same id: a hit is confirmed if the PC body holds the remapped id at that
offset, rejected if it holds the original value.  A (class, function) pair is
allowed when it has confirmations and no rejections; pairs never seen on a
PC-paired object are allowed when the function is allowed for some other class
and never rejected anywhere.

Output (JSON): {"fields": {"<oid>": [[offset, fn], ...]}, "allowed": [[cls, fn], ...],
                "judged": {...}}

Usage: python tools/research/idfields.py TRACE [TRACE ...] --out out/traces/idfields.json
"""
from __future__ import annotations

import argparse
import array
import bisect
import json
import mmap
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import convert
import datafile
import forge
import objindex

PC_DIR = objindex.PC_DIR


def bswap32(v):
    return int.from_bytes(v.to_bytes(4, "little"), "big")


def event(words, r, cur):
    """Object begin (1) opens, end (2) of the open object closes."""
    if words[r] & 0xFF == 1:
        return words[r + 1], words[r + 3]
    if cur and words[r + 1] == cur[0]:
        return None
    return cur


def scan(path, keys_le):
    """-> list of (oid, cls, offset, value_be, fn) for 4-wide loads of a key."""
    hits = []
    with open(path, "rb") as fh:
        mm = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
        words = memoryview(mm).cast("I")
        n = len(words) // 4
        step = 1 << 22
        cur = None  # (oid, cls) of the open object (begin/end are not nested)
        for base in range(0, n, step):
            end = min(n, base + step)
            w0 = words[base * 4:end * 4:4].tolist()
            bv = words[base * 4 + 2:end * 4:4].tolist()
            idx = [i for i, v in enumerate(bv) if v in keys_le]
            # object begin/end records in this window
            ev = [i for i, t in enumerate(w0) if (t & 0xFF) in (1, 2)]
            j = 0
            for i in idx:
                while j < len(ev) and ev[j] < i:
                    cur = event(words, (base + ev[j]) * 4, cur)
                    j += 1
                r = (base + i) * 4
                t, wdt = words[r] & 0xFF, (words[r] >> 8) & 0xFF
                if t == 3 and wdt == 4 and cur:
                    hits.append((cur[0], cur[1], words[r + 1], bswap32(words[r + 2]), words[r + 3]))
            while j < len(ev):
                cur = event(words, (base + ev[j]) * 4, cur)
                j += 1
        words.release()
        mm.close()
    return hits


def pc_bodies(ids, index_dir, pc_dir=PC_DIR, tag=None):
    """PC bodies (LE) of the given object ids, from the forges the index names."""
    where = defaultdict(set)
    for r in objindex.load(index_dir, "pc", tag or objindex.pc_tag(pc_dir)):
        if r.get("id") in ids:
            where[r["forge"]].add(r["entry"])
    out = {}
    for fn, entries in where.items():
        fg = forge.Forge.open(os.path.join(pc_dir, fn))
        for e in fg.entries:
            if e.name not in entries:
                continue
            raw = fg.read(e)
            try:
                df = datafile.DataFile.parse(raw)
            except Exception:
                continue
            for oid, obj in df.objects:
                if oid in ids and oid not in out:
                    size = struct.unpack_from("<I", obj, 4)[0]
                    out[oid] = obj[len(obj) - size:]
    return out


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("traces", nargs="+")
    ap.add_argument("--out", required=True)
    ap.add_argument("--index", default=convert.INDEX_DIR)
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--pc-tag", help="PC index tag (default: derived from --pc-dir)")
    a = ap.parse_args(argv)
    tag = a.pc_tag or objindex.pc_tag(a.pc_dir)
    remap = convert.build_remap(a.index, tag)
    keys_le = frozenset(bswap32(k) for k in remap)
    hits = []
    for p in a.traces:
        h = scan(p, keys_le)
        convert.log(f"{os.path.basename(p)}: {len(h)} hits")
        hits += h
    per_obj = defaultdict(set)
    for oid, cls, off, val, fn in hits:
        per_obj[oid].add((off, fn, cls, val))
    pcb = pc_bodies(set(per_obj), a.index, a.pc_dir, tag)
    judged = defaultdict(Counter)  # (cls, fn) -> confirm/reject/other
    for oid, fields in per_obj.items():
        body = pcb.get(oid)
        if body is None:
            continue
        for off, fn, cls, val in fields:
            if off + 4 > len(body):
                continue
            v = struct.unpack_from("<I", body, off)[0]
            k = "confirm" if v == remap[val] else "reject" if v == val else "other"
            judged[cls, fn][k] += 1
    rejected_fns = {fn for (c, fn), j in judged.items() if j["reject"]}
    good_fns = {fn for (c, fn), j in judged.items() if j["confirm"] and not j["reject"]}
    allowed = set()
    for oid, fields in per_obj.items():
        for off, fn, cls, val in fields:
            j = judged.get((cls, fn))
            if j:
                if j["confirm"] and not j["reject"]:
                    allowed.add((cls, fn))
            elif fn in good_fns and fn not in rejected_fns:
                allowed.add((cls, fn))
    out = {
        "fields": {str(oid): sorted([off, fn] for off, fn, cls, val in f if (cls, fn) in allowed)
                   for oid, f in per_obj.items()},
        "allowed": sorted([c, fn] for c, fn in allowed),
        "judged": {f"{c:#010x}/{fn:#x}": dict(j) for (c, fn), j in sorted(judged.items())},
        "unjudged": sorted({f"{cls:#010x}/{fn:#x}" for f in per_obj.values() for _, fn, cls, _ in f
                            if (cls, fn) not in judged}),
    }
    out["fields"] = {k: v for k, v in out["fields"].items() if v}
    with open(a.out, "w") as fh:
        json.dump(out, fh, indent=0)
    convert.log(f"objects with id fields: {len(out['fields'])}, allowed pairs {len(allowed)}")
    for k, j in out["judged"].items():
        convert.log(f"  {k} {j}")
    convert.log(f"  unjudged: {out['unjudged']}")


if __name__ == "__main__":
    main(sys.argv[1:])
