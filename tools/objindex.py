"""Index every serialized object of a set of forges.

For each forge entry (FILEDATA) and each object in it, records
  side, forge, entry id, entry name, object id, class id, object name,
  body size, flag, crc32 of the body
into a gzip'd JSON-lines file, one object per line.  The index is what
convert.py uses to pair 360 base-game objects with their PC counterparts
(the generated object ids differ between platforms for some classes) and to
decide which DLC objects override base ones.

Usage: python tools/objindex.py [--out out/index] [--jobs N]
Writes OUT/{pc,base,dlc}.jsonl.gz.
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import glob
import gzip
import json
import os
import struct
import sys
import zlib

import datafile
import forge

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PC_DIR = "D:/Games/Steam/steamapps/common/Prince of Persia"
X360_DIR = os.path.join(ROOT, "assets", "base")
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")


def envelope(obj: bytes, e: str):
    """-> (class id, object name, flag, body offset) of one serialized object."""
    cid, size, nl = struct.unpack_from(e + "III", obj)
    name = obj[12:12 + nl].split(b"\0", 1)[0].decode("latin-1")
    flag = obj[12 + nl] if 12 + nl < len(obj) else 0
    return cid, name, flag, len(obj) - size


def index_forge(task):
    side, path = task
    rows = []
    fg = forge.Forge.open(path)
    for ent in fg.entries:
        try:
            raw = fg.read(ent)
            if raw[:8] != b"FILEDATA":
                continue
            df = datafile.DataFile.parse(raw)
        except Exception as ex:  # GlobalMetaFile and a few others are not object containers
            rows.append({"side": side, "forge": os.path.basename(path), "eid": ent.id,
                         "entry": ent.name, "error": str(ex)})
            continue
        for k, (oid, obj) in enumerate(df.objects):
            cid, name, flag, bs = envelope(obj, df.endian)
            rows.append({"side": side, "forge": os.path.basename(path), "eid": ent.id,
                         "entry": ent.name, "k": k, "id": oid, "c": cid, "name": name,
                         "n": len(obj) - bs, "flag": flag, "crc": zlib.crc32(obj[bs:])})
    return side, path, rows


def forges(pc_dir, x_dir, dlc_dir, sounds):
    out = []
    for side, d, pre in (("pc", pc_dir, "DataPC"), ("base", x_dir, "Data360"), ("dlc", dlc_dir, "Data360")):
        for p in sorted(glob.glob(os.path.join(d, pre + "*.forge"))):
            if side == "base" and os.path.exists(os.path.join(dlc_dir, os.path.basename(p))):
                continue  # DLC files are hard-linked into assets/base as well
            if not sounds and "StreamedSounds" in p:
                continue
            out.append((side, p))
    return out


def load(out_dir: str, side: str):
    with gzip.open(os.path.join(out_dir, side + ".jsonl.gz"), "rt") as fh:
        return [json.loads(line) for line in fh]


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "index"))
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--x360-dir", default=X360_DIR)
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    ap.add_argument("--sounds", action="store_true", help="include StreamedSounds forges")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) - 2)))
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    tasks = sorted(forges(a.pc_dir, a.x360_dir, a.dlc_dir, a.sounds), key=lambda t: -os.path.getsize(t[1]))
    sinks = {s: gzip.open(os.path.join(a.out, s + ".jsonl.gz"), "wt") for s in ("pc", "base", "dlc")}
    with cf.ProcessPoolExecutor(max_workers=a.jobs) as ex:
        for f in cf.as_completed([ex.submit(index_forge, t) for t in tasks]):
            side, path, rows = f.result()
            for r in rows:
                sinks[side].write(json.dumps(r, separators=(",", ":")) + "\n")
            print(f"{side:4} {os.path.basename(path)}: {len(rows)} rows", file=sys.stderr)
    for s in sinks.values():
        s.close()


if __name__ == "__main__":
    main(sys.argv[1:])
