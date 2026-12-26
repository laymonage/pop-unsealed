"""Nested-object extents of the DLC objects, from the runtime trace (light traces are enough).

Input: trace files written by research/recomp/src/serial_trace.cpp with the NEST records
  5 NEST_BEGIN a=body offset of the nested objId  b=class id  c=object id
  6 NEST_END   a=body offset just past the nested object's last byte
(plus 1 OBJ_BEGIN / 2 OBJ_END).  Body = last bodySize bytes of the forge object,
offset 0 = objId (u32), 4 = classId (u32) of the top-level object, big-endian.

Output out/traces/nest.jsonl, one line per complete top-level DLC object that has nested
objects:  {"id", "c" class id, "nest": [[start, end, classId, objId, depth], ...]}
sorted by start (parents before children); depth 1 = directly inside the top-level
object.  `start` is the offset of the nested objId, start+4 holds its classId.

Validation against the 360 forge bytes (assets/epilogue/Data360_*.forge): u32 BE at
start+4 == classId, u32 at start == objId, ends monotone/proper (children inside the
parent, siblings disjoint), end <= body size.  Coverage: DLC objects whose class or any
nested class is absent from out/pcexe/pc_class_ids.json.

Usage: python tools/research/nestmap.py TRACE... [--out out/traces/nest.jsonl]
"""
from __future__ import annotations

import argparse
import json
import mmap
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile
import forge

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")
OUT = os.path.join(ROOT, "out", "traces", "nest.jsonl")
PC_IDS = os.path.join(ROOT, "out", "pcexe", "pc_class_ids.json")
REC = struct.Struct("<BBHIII")


def log(m):
    print(m, file=sys.stderr, flush=True)


def parse_traces(paths):
    """-> {id: (class, size, nest list)} for complete top-level objects (first complete occurrence)."""
    objs, stat = {}, Counter()
    for path in paths:
        if os.path.getsize(path) == 0:
            continue
        with open(path, "rb") as fh, mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ) as mm:
            cur = None
            stack, nest = [], []
            n = len(mm) // 16
            step = 1 << 16
            for s in range(0, n, step):
                for t, w, aux, a, b, c in REC.iter_unpack(mm[s * 16:min(n, s + step) * 16]):
                    if t == 1:
                        if cur is not None:
                            stat["incomplete"] += 1
                        cur, stack, nest = (a, b, c), [], []
                    elif cur is None:
                        continue
                    elif t == 5:
                        item = [a, None, b, c, len(stack) + 1]
                        stack.append(item)
                        nest.append(item)
                    elif t == 6:
                        if not stack:
                            stat["unbalanced_end"] += 1
                        else:
                            stack.pop()[1] = a
                    elif t == 2 and cur[0] == a:
                        if stack:
                            stat["open_at_end"] += 1
                        elif a in objs:
                            stat["duplicate"] += 1
                            if objs[a][2] != nest:
                                stat["duplicate_differs"] += 1
                        else:
                            objs[a] = (cur[2], cur[1], nest)
                        cur = None
            if cur is not None:
                stat["incomplete"] += 1
    return objs, stat


def load_dlc(dlc_dir):
    """{id: (forge, class id from body, body bytes)} for every FILEDATA object of the DLC forges."""
    out = {}
    for name in sorted(os.listdir(dlc_dir)):
        if not (name.startswith("Data360") and name.endswith(".forge")) or "StreamedSounds" in name:
            continue
        fg = forge.Forge.open(os.path.join(dlc_dir, name))
        for e in fg.entries:
            raw = fg.read(e)
            if raw[:8] != b"FILEDATA":
                continue
            try:
                df = datafile.DataFile.parse(raw)
            except Exception:
                continue
            for oid, obj in df.objects:
                bs = struct.unpack_from(">I", obj, 4)[0]
                out.setdefault(oid, []).append((name, obj[len(obj) - bs:]))
        log(f"  {name}: {len(out)} objects so far")
    return out


def load(path=OUT):
    """nest.jsonl -> {id: [[start, end, classId, objId, depth], ...]}"""
    d = {}
    with open(path) as fh:
        for line in fh:
            r = json.loads(line)
            d[r["id"]] = r["nest"]
    return d


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("traces", nargs="+")
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    a = ap.parse_args(argv)
    objs, stat = parse_traces(a.traces)
    log(f"traced complete top-level objects: {len(objs)}  {dict(stat)}")
    dlc = load_dlc(a.dlc_dir)
    pc = set(json.load(open(PC_IDS)))
    bad = Counter()
    examples = []
    rows = []
    cls_of = {}
    for oid, (c, n, nest) in objs.items():
        if oid not in dlc:
            bad["not_in_dlc"] += 1
            continue
        bodies = dlc[oid]
        body = next((b for _, b in bodies if len(b) == n), None)
        if body is None:
            bad["size_mismatch"] += 1
            continue
        ok = struct.unpack_from(">II", body, 0) == (oid, c)
        if not ok:
            bad["top_header"] += 1
        nest.sort(key=lambda x: (x[0], -x[1]))
        par = [(0, n)]
        for s, e, cid, nid, dep in nest:
            while len(par) > 1 and s >= par[-1][1]:
                par.pop()
            if e is None or not (par[-1][0] <= s and e <= par[-1][1] and s + 8 <= e <= n) or dep != len(par):
                bad["improper"] += 1
                if len(examples) < 5:
                    examples.append((oid, s, e, dep, par[-1]))
            elif struct.unpack_from(">II", body, s) != (nid, cid):
                bad["header_mismatch"] += 1
                if len(examples) < 5:
                    examples.append((oid, s, e, cid, body[s:s + 8].hex()))
            else:
                bad["ok_nested"] += 1
            par.append((s, e if e is not None else n))
        cls_of[oid] = {c, *(x[2] for x in nest)}
        if nest:
            rows.append({"id": oid, "c": c, "nest": nest})
    os.makedirs(os.path.dirname(a.out), exist_ok=True)
    with open(a.out, "w") as fh:
        for r in rows:
            fh.write(json.dumps(r, separators=(",", ":")) + "\n")
    log(f"wrote {len(rows)} objects with nests -> {a.out}")
    log(f"validation: {dict(bad)} examples: {examples}")
    # coverage
    need = set()
    for oid, lst in dlc.items():
        c = struct.unpack_from(">I", lst[0][1], 4)[0] if len(lst[0][1]) >= 8 else 0
        if c not in pc:
            need.add(oid)
    traced_need = {o for o in need if o in objs}
    for o in objs:
        if o in dlc and any(c not in pc for c in cls_of.get(o, ())):
            need.add(o)
    need_t = {o for o in need if o in objs}
    absent_nested = {c for o in cls_of for c in cls_of[o] if c not in pc}
    log(f"DLC objects: {len(dlc)}; traced: {sum(1 for o in dlc if o in objs)}")
    log(f"DLC objects with a PC-absent class (top-level or nested, among traced): {len(need_t)}; "
        f"top-level absent: {len(traced_need)}/{sum(1 for o in dlc if o in need and struct.unpack_from('>I', dlc[o][0][1], 4)[0] not in pc)}")
    log(f"PC-absent classes seen: {len(absent_nested)}")
    untraced = [o for o in dlc if o not in objs]
    json.dump({"traced": len(objs), "dlc": len(dlc), "untraced_ids": untraced[:200], "bad": dict(bad),
               "absent_classes": sorted(absent_nested)}, open(os.path.join(os.path.dirname(a.out), "nest_report.json"), "w"))


if __name__ == "__main__":
    main(sys.argv[1:])
