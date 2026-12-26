"""Compare two directories of converted PC forges (e.g. out/pc vs out/pc_gog).

Per forge: same/different (byte hash), then per entry the objects are paired by
object id.  Reported: objects only in A / only in B (ids remapped to different
PC base objects), objects with the same id but a different body (split into
"id words only" = every differing u32 is an object id that exists in the PC
index of either install, and "other"), and the classes involved.

Usage: python tools/research/pcdiff.py A_DIR B_DIR [--index out/index] [--json OUT]
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile
import forge
import objindex


def sha(path):
    h = hashlib.sha1()
    with open(path, "rb") as fh:
        while b := fh.read(1 << 22):
            h.update(b)
    return h.hexdigest()


def objects(fg, e):
    raw = fg.read(e)
    if raw[:8] != b"FILEDATA":
        return None, raw
    try:
        return {oid: obj for oid, obj in datafile.DataFile.parse(raw).objects}, raw
    except Exception:
        return None, raw


def body(obj):
    size = struct.unpack_from("<I", obj, 4)[0]
    return obj[len(obj) - size:]


def info(obj):
    cid, _, nl = struct.unpack_from("<III", obj)
    return cid, obj[12:12 + nl].split(b"\0", 1)[0].decode("latin-1")


def classify(a, b, known):
    ba, bb = body(a), body(b)
    if len(ba) != len(bb):
        return "size"
    n = len(ba) // 4
    wa, wb = struct.unpack_from(f"<{n}I", ba), struct.unpack_from(f"<{n}I", bb)
    d = [(x, y) for x, y in zip(wa, wb) if x != y]
    if len(ba) % 4 == 0 and d and all(x in known and y in known for x, y in d):
        return "ids"
    return "other"


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("a")
    ap.add_argument("b")
    ap.add_argument("--index", default=os.path.join(objindex.ROOT, "out", "index"))
    ap.add_argument("--json")
    a = ap.parse_args(argv)
    known = set()
    for f in os.listdir(a.index):
        if f.startswith("pc") and f.endswith(".jsonl.gz") and f != "pc.jsonl.gz":
            import gzip
            with gzip.open(os.path.join(a.index, f), "rt") as fh:
                for line in fh:
                    r = json.loads(line)
                    if "id" in r:
                        known.add(r["id"])
    names = sorted(n for n in os.listdir(a.a) if n.endswith(".forge") and os.path.exists(os.path.join(a.b, n)))
    report = {}
    for n in names:
        pa, pb = os.path.join(a.a, n), os.path.join(a.b, n)
        same = os.path.getsize(pa) == os.path.getsize(pb) and sha(pa) == sha(pb)
        r = {"same": same, "size": [os.path.getsize(pa), os.path.getsize(pb)]}
        report[n] = r
        print(f"{n}: {'SAME' if same else 'DIFFERENT'} ({r['size'][0]} / {r['size'][1]} bytes)", flush=True)
        if same:
            continue
        fa, fb = forge.Forge.open(pa), forge.Forge.open(pb)
        eb = {e.name: e for e in fb.entries}
        only_a, only_b, ids, other, size = Counter(), Counter(), Counter(), Counter(), Counter()
        ex = defaultdict(list)
        total = ndiff_entries = raw_diff = 0
        for e in fa.entries:
            if e.name not in eb:
                continue
            oa, rawa = objects(fa, e)
            ob, rawb = objects(fb, eb[e.name])
            if oa is None or ob is None:
                raw_diff += rawa != rawb
                continue
            total += len(oa)
            ent_diff = False
            for oid in oa.keys() - ob.keys():
                only_a[info(oa[oid])[0]] += 1; ent_diff = True
                if len(ex["A"]) < 5: ex["A"].append(f"{oid:#x} {info(oa[oid])[1]}")
            for oid in ob.keys() - oa.keys():
                only_b[info(ob[oid])[0]] += 1; ent_diff = True
                if len(ex["B"]) < 5: ex["B"].append(f"{oid:#x} {info(ob[oid])[1]}")
            for oid in oa.keys() & ob.keys():
                if oa[oid] != ob[oid]:
                    ent_diff = True
                    k = classify(oa[oid], ob[oid], known)
                    {"ids": ids, "other": other, "size": size}[k][info(oa[oid])[0]] += 1
                    if k != "ids" and len(ex[k]) < 5: ex[k].append(f"{oid:#x} {info(oa[oid])[1]}")
            ndiff_entries += ent_diff
        hexed = lambda c: {f"{k:#010x}": v for k, v in c.most_common()}
        r.update(objects=total, entries_differing=ndiff_entries, non_object_entries_differing=raw_diff,
                 only_in_a=sum(only_a.values()), only_in_b=sum(only_b.values()),
                 body_ids_only=sum(ids.values()), body_other=sum(other.values()), body_size=sum(size.values()),
                 classes={"only_a": hexed(only_a), "only_b": hexed(only_b), "ids_only": hexed(ids),
                          "other": hexed(other), "size": hexed(size)}, examples=dict(ex))
        print(f"  objects {total}, entries differing {ndiff_entries}, raw entries differing {raw_diff}")
        print(f"  only in A {r['only_in_a']}, only in B {r['only_in_b']}; same id: id-words-only {r['body_ids_only']}, "
              f"other {r['body_other']}, size {r['body_size']}")
        for k, c in r["classes"].items():
            if c:
                print(f"  {k}: " + ", ".join(f"{cl}x{v}" for cl, v in list(c.items())[:12]))
        sys.stdout.flush()
    if a.json:
        with open(a.json, "w") as fh:
            json.dump(report, fh, indent=1)


if __name__ == "__main__":
    main(sys.argv[1:])
