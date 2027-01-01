"""Index every serialized object of a set of forges.

For each forge entry (FILEDATA) and each object in it, records
  side, forge, entry id, entry name, object id, class id, object name,
  body size, flag, crc32 of the body
into a gzip'd JSON-lines file, one object per line.  The index is what
convert.py uses to pair 360 base-game objects with their PC counterparts
(the generated object ids differ between platforms for some classes) and to
decide which DLC objects override base ones.

The bodies of the PC's SoundBao objects are kept as well, because the converter needs most of them and reading the forges again takes
longer than everything else here: OUT/pc_<tag>.sounds/<forge>.bin, each different body once, at the offset "at" of its rows.

Usage: python tools/objindex.py [--out out/index] [--jobs N]
Writes OUT/{pc_<tag>,base,dlc}.jsonl.gz (tag derived from --pc-dir, or --pc-tag).
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import glob
import gzip
import hashlib
import json
import mmap
import multiprocessing
import os
import re
import shutil
import struct
import sys
import zlib

import datafile
import forge
import games

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
PC_DIR = games.STEAM or games.GOG
X360_DIR = os.path.join(ROOT, "assets", "base")
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")
SOUNDBAO = 0xD8295DCB


def envelope(obj: bytes, e: str):
    """-> (class id, object name, flag, body offset) of one serialized object."""
    cid, size, nl = struct.unpack_from(e + "III", obj)
    name = obj[12:12 + nl].split(b"\0", 1)[0].decode("latin-1")
    flag = obj[12 + nl] if 12 + nl < len(obj) else 0
    return cid, name, flag, len(obj) - size


read_bytes = None  # in the worker processes: how much all of them have read, for the progress


def share(counter):
    global read_bytes
    read_bytes = counter


def index_forge(task):
    side, path, sounds = task
    if side != "pc":
        return side, path, index_entries(side, path, None)
    with open(os.path.join(sounds, os.path.basename(path) + ".bin"), "wb") as fh:
        return side, path, index_entries(side, path, fh)


def index_entries(side, path, sounds):
    """sounds: file for the bodies of the SoundBaos, or None"""
    rows = []
    known = {}  # hash of a body -> its offset in that file
    fg = forge.Forge.open(path)
    for ent in fg.entries:
        with read_bytes.get_lock():
            read_bytes.value += ent.size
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
            row = {"side": side, "forge": os.path.basename(path), "eid": ent.id,
                   "entry": ent.name, "k": k, "id": oid, "c": cid, "name": name,
                   "n": len(obj) - bs, "flag": flag, "crc": zlib.crc32(obj[bs:])}
            if sounds and cid == SOUNDBAO:
                key = hashlib.sha1(obj[bs:]).digest()
                if key not in known:
                    known[key] = sounds.tell()
                    sounds.write(obj[bs:])
                row["at"] = known[key]
            rows.append(row)
    return rows


def is_ours(path):
    """A forge of the Epilogue, which the PC game does not have by itself"""
    name = os.path.basename(path).lower()
    return "dlcworld" in name or name.endswith("_dlc.forge")


def forges(pc_dir, x_dir, dlc_dir, sounds):
    out = []
    for side, d, pre in (("pc", pc_dir, "DataPC"), ("base", x_dir, "Data360"), ("dlc", dlc_dir, "Data360")):
        for p in sorted(glob.glob(os.path.join(d, pre + "*.forge"))):
            if side == "base" and os.path.exists(os.path.join(dlc_dir, os.path.basename(p))):
                continue  # DLC files are hard-linked into assets/base as well
            if side == "pc" and is_ours(p):
                continue  # the mod is installed there: our own converted files
            if not sounds and "StreamedSounds" in p:
                continue
            out.append((side, p))
    return out


def pc_tag(pc_dir: str) -> str:
    """Short per-install tag (from the install dir) that keys every PC-derived index/cache."""
    p = os.path.abspath(pc_dir).replace("\\", "/").rstrip("/").split("/")
    return re.sub(r"[^a-z0-9]+", "_", "_".join(p[-2:]).lower()).strip("_")


def index_path(out_dir: str, side: str, tag: str | None = None) -> str:
    """out/index/pc_<tag>.jsonl.gz for the PC side, <side>.jsonl.gz otherwise."""
    if side == "pc":
        return os.path.join(out_dir, f"pc_{tag or pc_tag(PC_DIR)}.jsonl.gz")
    return os.path.join(out_dir, side + ".jsonl.gz")


def load(out_dir: str, side: str, tag: str | None = None):
    """The rows, sorted by forge: the file has the forges in the order in which the processes finished, and the converter takes the first
    object of a name."""
    with gzip.open(index_path(out_dir, side, tag), "rt") as fh:
        return sorted(map(json.loads, fh), key=lambda r: r["forge"])


def sounds_dir(out_dir: str, tag: str) -> str:
    return os.path.join(out_dir, f"pc_{tag}.sounds")


def sound_bodies(out_dir: str, tag: str, rows):
    """-> (row, body) for rows of the PC's SoundBaos, in their order; equal bodies of a forge are the same object"""
    files, known = {}, {}
    try:
        for r in rows:
            if "at" not in r:
                sys.exit("the object index is from an older version: run tools/objindex.py")
            f, at = r["forge"], r["at"]
            if (f, at) not in known:
                if f not in files:
                    with open(os.path.join(sounds_dir(out_dir, tag), f + ".bin"), "rb") as fh:
                        files[f] = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
                known[f, at] = files[f][at:at + r["n"]]
            yield r, known[f, at]
    finally:
        for m in files.values():
            m.close()


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=os.path.join(ROOT, "out", "index"))
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--x360-dir", default=X360_DIR)
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    ap.add_argument("--pc-tag", help="index name suffix (default: derived from --pc-dir)")
    ap.add_argument("--only", choices=("pc", "base", "dlc"), action="append",
                    help="index only these sides (default: all)")
    ap.add_argument("--sounds", action="store_true", help="include StreamedSounds forges")
    ap.add_argument("--jobs", type=int, default=max(1, min(6, (os.cpu_count() or 2) - 2)))
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    sides = a.only or ["pc", "base", "dlc"]
    tag = a.pc_tag or pc_tag(a.pc_dir)
    sounds = sounds_dir(a.out, tag)
    if "pc" in sides:
        shutil.rmtree(sounds, ignore_errors=True)
        os.makedirs(sounds, exist_ok=True)
    tasks = sorted(((*t, sounds) for t in forges(a.pc_dir, a.x360_dir, a.dlc_dir, a.sounds) if t[0] in sides),
                   key=lambda t: -os.path.getsize(t[1]))
    if not tasks:
        sys.exit("no forges found")
    # written aside first: a run that stops half way must not leave a short index behind
    sinks = {s: gzip.open(index_path(a.out, s, tag) + ".part", "wt") for s in sides}
    done, total = multiprocessing.Value("q"), sum(os.path.getsize(p) for _, p, _ in tasks)
    with cf.ProcessPoolExecutor(max_workers=a.jobs, initializer=share, initargs=(done,)) as ex:
        left = {ex.submit(index_forge, t) for t in tasks}
        while left:
            finished, left = cf.wait(left, timeout=1, return_when=cf.FIRST_COMPLETED)
            for f in finished:
                side, path, rows = f.result()
                for r in rows:
                    sinks[side].write(json.dumps(r, separators=(",", ":")) + "\n")
                print(f"{side:4} {os.path.basename(path)}: {len(rows)} rows", file=sys.stderr)
            print(f"  read {done.value >> 20}/{total >> 20} MB", file=sys.stderr, flush=True)
    for s, f in sinks.items():
        f.close()
        os.replace(index_path(a.out, s, tag) + ".part", index_path(a.out, s, tag))


if __name__ == "__main__":
    main(sys.argv[1:])
