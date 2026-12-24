"""Convert Xbox 360 Epilogue DLC forges into PC forges.

Pipeline per forge (Data360_X.forge -> DataPC_X.forge):
  - the container prefix (headers, index table, name table, up to the first
    entry) is little-endian on both platforms and copied; index and name
    entries get the new sizes and offsets.  Entries stay 0x800-aligned.
  - FILEDATA entries are decompressed (big-endian blocks), every object is
    converted, and both blocks are written little-endian with stored
    (uncompressed) chunks, which PC forges also use.  Chunk checksum =
    Adler-32 with initial value 0 over the stored bytes.
  - other entries (GlobalMetaFile, streamed BAO files) are copied for now.

Object conversion:
  envelope   u32 class, u32 body size, u32 name len swapped; name, flag copied;
             flag==1 extra block: u16, u8, u32 n, n * (u64, u32)
  body       byte-swap map from the runtime trace (tools/tracemap.py
             objmap.jsonl, keyed by object id + body size)
  handlers   classes whose PC layout is not a plain swap register a function in
             convert_handlers.HANDLERS that gets the 360 body and its map and
             returns (PC body, PC map): TextureMap (untile, x360tex.py).
             Embedded Compiled* blobs (map code 254) are dispatched by the class
             id written before them (convert_handlers.BLOB_HANDLERS):
             CompiledMeshInstance and CompiledMesh (vertex/index buffers + tail).
             Bytes still unconverted (codes 254 blob / 255 copied / 0 unread)
             are reported per class in convert_report.json.
  SoundBao   audio.py: DLC sounds that exist on PC reuse the PC object; the
             rest are converted (XMA decoded and re-encoded as PCM / Ogg Vorbis
             with ffmpeg; cache in out/cache/audio), including their resources
             and the StreamedSounds forge entries.
  id remap   some generated object ids differ between platforms (SoundBao,
             MissionLU, a few LocalizationPackages).  Base-game 360 ids are
             paired with PC ids by class + object name (build_remap); object
             ids and the u32 id fields the game reads through sub_8217EDD8
             (tools/idfields.py) are rewritten.

  wrapping   (--wrap-absent, default on) objects whose class the PC exe lacks
             (out/pcexe/pc_class_ids.json) get a length prefix so the PC loader can skip
             them without a Serialize: objId, classId, u32 len, rest (len bytes).  Top-level
             and nested objects (extents from tools/nestmap.py), innermost first, so an
             absent class inside an absent class sits inside its parent's blob.  Writes
             out/pc/wrapped_classes.json and out/pc/extents.jsonl (per top-level object:
             converted body length and nested extents in converted offsets).

Inputs: out/traces/o_all/objmap.jsonl (tracemap.py), out/index (objindex.py),
out/traces/idfields.json (idfields.py).

Usage: python tools/convert.py [--forge NAME ...] [--out out/pc] [--objmap ...]
"""
from __future__ import annotations

import argparse
import array
import bisect
import json
import os
import struct
import sys
import time
import zlib
from collections import Counter, defaultdict

import audio
import nestmap
import datafile
import forge
import objindex
from convert_handlers import (BLOB, ENTITY, HANDLERS, MESH, U16_BLOB_OBJECTS, convert_blobs, convert_env_object,
                              grass_instances, split_compiled_meshes, swap16_blob_runs, swap_runs)

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")
OBJMAP = os.path.join(ROOT, "out", "traces", "o_all", "objmap.jsonl")
OUT_DIR = os.path.join(ROOT, "out", "pc")
INDEX_DIR = os.path.join(ROOT, "out", "index")
CACHE_DIR = os.path.join(ROOT, "out", "cache")
PC_DIR = objindex.PC_DIR
X360_DIR = objindex.X360_DIR
IDFIELDS = os.path.join(ROOT, "out", "traces", "idfields.json")

ALIGN = 0x800
CHUNK = 0x8000            # max chunk size used by both platforms (mc1 = mc2 = 0x8000)
CODE_NAMES = {0: "unread", 254: "blob", 255: "copied"}


def log(msg):
    print(msg, file=sys.stderr, flush=True)


# ---------------------------------------------------------------- blocks

def adler0(data: bytes) -> int:
    """Chunk checksum: Adler-32 whose 'a' sum starts at 0 instead of 1."""
    adl = zlib.adler32(data)
    a = ((adl & 0xFFFF) - 1) % 65521
    b = ((adl >> 16) - len(data)) % 65521
    return (b << 16) | a


def write_block(data: bytes, e: str = "<") -> bytes:
    """Compressed block with stored chunks (usize == csize)."""
    chunks = [data[i:i + CHUNK] for i in range(0, len(data), CHUNK)] or [b""]
    out = bytearray(struct.pack(e + "QHBHHH", datafile.MAGIC, 1, 2, CHUNK, CHUNK, len(chunks)))
    for c in chunks:
        n = len(c) & 0xFFFF  # 0 encodes 0x10000 (never reached with 0x8000 chunks)
        out += struct.pack(e + "HH", n, n)
    for c in chunks:
        out += struct.pack(e + "I", adler0(c)) + c
    return bytes(out)


def write_filedata(header: bytes, objects, e: str = "<") -> bytes:
    table = struct.pack(e + "H", len(objects)) + b"".join(struct.pack(e + "II", i, len(b)) for i, b in objects)
    body = write_block(table, e) + write_block(b"".join(b for _, b in objects), e)
    hdr = bytearray(header)
    struct.pack_into("<I", hdr, 0x18B, len(body))  # entry size (excludes the 0x1B8 header)
    return bytes(hdr) + body


# ---------------------------------------------------------------- swap maps

class Maps:
    def __init__(self, path):
        self.by_id = {}
        t = time.time()
        with open(path) as fh:
            for line in fh:
                d = json.loads(line)
                self.by_id[d["id"]] = (d["n"], d["m"])
        log(f"objmap: {len(self.by_id)} maps ({time.time() - t:.1f}s)")

    def get(self, oid, n):
        v = self.by_id.get(oid)
        if v is None or v[0] != n:
            return None
        return v[1]


def build_remap(index_dir: str, tag: str | None = None) -> dict:
    """360 object id -> PC object id for base-game objects whose generated id
    differs between platforms (SoundBao above all; paired by class + object
    name, only where the name is unique on both sides).  DLC objects keep their
    id unless it is one of these base ids (the DLC carries copies of them)."""
    pc, x = defaultdict(set), defaultdict(set)
    for side, dst in (("pc", pc), ("base", x)):
        for r in objindex.load(index_dir, side, tag):
            if "id" in r:
                dst[r["c"], r["name"]].add(r["id"])
    remap = {}
    for k, ids in x.items():
        p = pc.get(k)
        if p and len(ids) == 1 and len(p) == 1 and ids != p:
            remap[next(iter(ids))] = next(iter(p))
    log(f"id remap: {len(remap)} base ids differ on PC")
    if len(remap) < 20000:
        sys.exit("the object index is incomplete: run tools/objindex.py")
    return remap


# ---------------------------------------------------------------- objects

def split_envelope(obj: bytes, e=">"):
    cid, size, nl = struct.unpack_from(e + "III", obj)
    flag = obj[12 + nl]
    return cid, size, nl, flag, len(obj) - size


def swap_extra(x: bytes) -> bytes:
    """Envelope extra block (flag == 1): u16, u8, u32 n, n * (u64, u32)."""
    a, b, n = struct.unpack_from(">HBI", x)
    out = bytearray(struct.pack("<HBI", a, b, n))
    for i in range(n):
        q, d = struct.unpack_from(">QI", x, 7 + 12 * i)
        out += struct.pack("<QI", q, d)
    if 7 + 12 * n != len(x):
        raise ValueError(f"extra block {len(x)} bytes, expected {7 + 12 * n}")
    return bytes(out)


class Converter:
    def __init__(self, maps: Maps, remap: dict | None = None, id_fields: dict | None = None):
        self.maps = maps
        self.remap = remap or {}
        self.id_fields = id_fields or {}     # object id -> body offsets of u32 object-id fields
        self.stats = Counter()
        self.left = defaultdict(Counter)     # class -> code -> bytes left unconverted
        self.remapped = Counter()            # class -> remapped u32 fields
        self.problems = []
        self.sounds = None                   # audio.Sounds (body + stream overrides)
        self.nest = None                     # wrap mode: object id -> nest list (360 offsets); None = off
        self.absent = set()                  # class ids missing from the PC exe
        self.wrapped = Counter()             # class -> objects wrapped
        self.extents = []                    # extents.jsonl rows
        self.forge_name = ""

    def problem(self, msg):
        self.stats["problems"] += 1
        if len(self.problems) < 200:
            self.problems.append(msg)

    def apply_remap(self, oid, cid, out: bytearray):
        """Rewrite the object's own id and the id fields idfields.py found."""
        if not self.remap:
            return
        offs = self.id_fields.get(oid, ())
        if oid in self.remap:
            offs = (0, *offs)
        for p in offs:
            v = struct.unpack_from("<I", out, p)[0]
            if v in self.remap:
                struct.pack_into("<I", out, p, self.remap[v])
                self.remapped[cid] += 1

    def remap_prefix(self, out: bytearray):
        """SoundBao: object id and linked ids at the start of the body."""
        n = struct.unpack_from("<I", out, 12)[0]
        for p in (0, *range(16, 16 + 4 * n, 4)):
            v = struct.unpack_from("<I", out, p)[0]
            if v in self.remap:
                struct.pack_into("<I", out, p, self.remap[v])
                self.remapped[audio.SOUNDBAO] += 1

    def object(self, oid: int, obj: bytes) -> bytes:
        cid, size, nl, flag, bs = split_envelope(obj)
        head = bytearray(struct.pack("<III", cid, size, nl)) + obj[12:13 + nl]
        if flag == 1:
            head += swap_extra(obj[13 + nl:bs])
        elif bs != 13 + nl:
            raise ValueError(f"{oid:#x}: flag {flag} with {bs - 13 - nl} extra bytes")
        body = obj[bs:]
        m = self.maps.get(oid, len(body))
        self.stats["objects"] += 1
        snd = self.sounds.override.get(oid) if self.sounds else None
        if snd is not None:
            out = bytearray(snd)
            if oid not in self.sounds.pc_original:
                self.remap_prefix(out)
        elif m is None:
            self.problem(f"{oid:#x} class {cid:#x}: no map for body of {len(body)} bytes")
            self.stats["no_map"] += 1
            out = bytearray(body)
        else:
            if cid in HANDLERS:
                out, m = HANDLERS[cid](self, oid, body, m)
                out = bytearray(out)
                self.stats["handled"] += 1
            elif (env := convert_env_object(body, m)) is not None:
                out = bytearray(env)
                self.stats["env_blob"] += 1
            else:
                out = swap_runs(body, m)
                if BLOB in m[::2]:
                    left = convert_blobs(self, cid, body, out, m)
                    if oid in U16_BLOB_OBJECTS:
                        left -= swap16_blob_runs(body, out, m)
                        self.stats["blob_u16_objects"] += 1
                    elif left >= 4096 and cid == MESH and (n := split_compiled_meshes(body, out, m)):  # only the goo; small leftovers are junk
                        left = max(0, left - n)
                        self.stats["blob_split_compiled_mesh"] += 1
                    if left:
                        self.left[cid]["blob"] += left
            for i in range(0, len(m), 2):
                if m[i] in CODE_NAMES and m[i] != BLOB:
                    self.left[cid][CODE_NAMES[m[i]]] += m[i + 1]
            self.apply_remap(oid, cid, out)
            if cid == ENTITY and 1 in m[::2]:
                out = grass_instances(self, body, out, m)
        if self.nest is not None:
            out = self.wrap(oid, cid, body, out)
        if len(out) != size:
            struct.pack_into("<I", head, 4, len(out))
        return bytes(head) + bytes(out)

    def wrap(self, oid, cid, body, out: bytearray) -> bytearray:
        """Length-prefix every PC-absent object (innermost first) and record the extents."""
        nest = [tuple(x) for x in self.nest.get(oid, ())]
        nodes = [(0, len(body), cid, oid)] + [(s, e, c, o) for s, e, c, o, _ in nest]
        todo = [n for n in nodes if n[2] in self.absent]
        if todo and len(out) != len(body):
            self.problem(f"{oid:#x} class {cid:#x}: handler changed the body size ({len(body)} -> {len(out)}); not wrapped")
            todo = []
        out = bytearray(out)
        ins = []   # original offsets of the inserted length fields
        for s, e, c, o in sorted(todo, reverse=True):
            end = e + 4 * sum(1 for p in ins if s < p <= e)
            out[s + 8:s + 8] = struct.pack("<I", end - (s + 8))
            ins.append(s + 8)
            self.wrapped[c] += 1
        if cid in self.absent and (0, len(body)) not in [(n[0], n[1]) for n in todo]:
            self.stats["absent_not_wrapped"] += 1
        ins.sort()
        sh = lambda x: x + 4 * bisect.bisect_right(ins, x)
        self.extents.append({"forge": self.forge_name, "id": self.remap.get(oid, oid), "c": cid, "n": len(out),
                             "nest": [[sh(s), sh(e), c, o, d] for s, e, c, o, d in
                                      sorted(nest, key=lambda x: (x[0], -x[1]))]})
        return out

    def entry(self, raw: bytes) -> bytes:
        df = datafile.DataFile.parse(raw)
        if df.endian != ">":
            raise ValueError("entry is not big-endian")
        objs = [(self.remap.get(oid, oid), self.object(oid, obj)) for oid, obj in df.objects]
        return write_filedata(df.header, objs)


# ---------------------------------------------------------------- forge writer

def pc_name(name: str) -> str:
    return name.replace("Data360", "DataPC", 1)


def convert_forge(conv: Converter, src: str, dst: str):
    conv.forge_name = pc_name(os.path.basename(src))
    fg = forge.Forge.open(src)
    if len(fg.blocks) != 1:
        raise ValueError(f"{src}: {len(fg.blocks)} index blocks (only 1 supported)")
    _, (count, _, idx_off, _, _, _, name_off, _) = fg.blocks[0]
    first = min(e.offset for e in fg.entries)
    with open(src, "rb") as fh:
        prefix = bytearray(fh.read(first))
    tmp = dst + ".part"
    with open(src, "rb") as fin, open(tmp, "wb") as out:
        out.write(prefix)
        pos = first
        new = {}
        for e in sorted(fg.entries, key=lambda e: e.offset):
            raw = fg.read(e)
            try:
                so = conv.sounds.stream_override.get((os.path.basename(src), e.name)) if conv.sounds else None
                if so is not None:
                    data = so
                    conv.stats["stream_files_converted"] += 1
                else:
                    data = conv.entry(raw) if raw[:8] == b"FILEDATA" and _is_block(raw) else raw
                if data is raw:
                    conv.stats["entries_copied"] += 1
                    if raw[0x1B8:0x1BB] == audio.BAO_SIG:
                        conv.stats["stream_files_left"] += 1
                else:
                    conv.stats["entries_converted"] += 1
            except Exception as ex:
                conv.problem(f"{os.path.basename(src)} {e.name}: {ex!r}; copied")
                data = raw
            pad = (-pos) % ALIGN
            out.write(b"\0" * pad)
            pos += pad
            out.write(data)
            size = len(data) - (0x1B8 if data[:8] == b"FILEDATA" else 0)
            new[e.id, e.offset] = (pos, size)
            pos += len(data)
            log(f"  {e.name}: {e.size} -> {size}")
        # index (u64 offset, u32 id, u32 size) and name entries (u32 size first)
        for i in range(count):
            off, eid, _ = struct.unpack_from("<QII", prefix, idx_off + 16 * i)
            npos, size = new[eid, off]
            struct.pack_into("<QII", prefix, idx_off + 16 * i, npos, eid, size)
            struct.pack_into("<I", prefix, name_off + 188 * i, size)
        extra = conv.sounds.added.get(os.path.basename(src), []) if conv.sounds else []
        if extra:
            add = []
            for e in extra:
                data = conv.sounds.stream_override.get((os.path.basename(src), e.name))
                if data is None:        # its sound failed to convert
                    continue
                pad = (-pos) % ALIGN
                out.seek(pos)
                out.write(b"\0" * pad + data)
                pos += pad
                add.append((e, pos, len(data) - 0x1B8))
                pos += len(data)
            add_entries(fg, prefix, add)
        out.seek(0)
        out.write(prefix)
    os.replace(tmp, dst)


def add_entries(fg: forge.Forge, prefix: bytearray, add):
    """New files [(forge.Entry, offset, size)] in a one-block forge, whose tables
    are sorted by id and have room up to index_end."""
    block, (count, _, idx_off, _, first, last, name_off, folders) = fg.blocks[0]
    total = count + len(add)
    if total > last - first + 1:
        raise ValueError("forge: index block full")
    rows = []                           # (id, index entry, name entry)
    for i in range(count):
        ie = bytes(prefix[idx_off + 16 * i:idx_off + 16 * i + 16])
        rows.append((struct.unpack_from("<I", ie, 8)[0], ie, bytes(prefix[name_off + 188 * i:name_off + 188 * (i + 1)])))
    for e, offset, size in add:
        rows.append((e.id, struct.pack("<QII", offset, e.id, size), forge.NAME_ENTRY.pack(
            size, e.hash, e.unk16, 0, 0, e.c, e.timestamp, e.name.encode("latin-1"), e.tail)))
    rows.sort(key=lambda r: r[0] - (1 << 32) if r[0] >> 31 else r[0])
    for i, (_, ie, ne) in enumerate(rows):
        prefix[idx_off + 16 * i:idx_off + 16 * i + 16] = ie
        ne = bytearray(ne)              # +0x1c next, +0x20 previous file
        struct.pack_into("<ii", ne, 0x1C, i + 1 if i + 1 < total else -1, i - 1)
        prefix[name_off + 188 * i:name_off + 188 * (i + 1)] = ne
    struct.pack_into("<I", prefix, fg.header_offset, total)
    struct.pack_into("<I", prefix, block, total)
    struct.pack_into("<I", prefix, folders, total - 1)      # the folder's file count - 1


def _is_block(raw: bytes) -> bool:
    return len(raw) >= 0x1C0 and struct.unpack_from(">Q", raw, 0x1B8)[0] == datafile.MAGIC


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    ap.add_argument("--forge", action="append", help="360 forge file name(s); default: all in --dlc-dir")
    ap.add_argument("--out", default=OUT_DIR, help="output dir (default out/pc)")
    ap.add_argument("--pc-dir", default=PC_DIR, help="PC install used as the reference (default: Steam)")
    ap.add_argument("--pc-tag", help="suffix of the PC index/cache files (default: derived from --pc-dir)")
    ap.add_argument("--objmap", default=OBJMAP)
    ap.add_argument("--index", default=INDEX_DIR, help="tools/objindex.py output (for the id remap)")
    ap.add_argument("--idfields", default=IDFIELDS, help="tools/idfields.py output")
    ap.add_argument("--wrap-absent", action=argparse.BooleanOptionalAction, default=True,
                    help="length-prefix objects of classes the PC exe lacks (needs out/traces/nest.jsonl)")
    ap.add_argument("--nest", default=nestmap.OUT, help="tools/nestmap.py output")
    ap.add_argument("--pc-classes", default=nestmap.PC_IDS)
    ap.add_argument("--no-remap", action="store_true")
    ap.add_argument("--no-audio", action="store_true", help="leave SoundBaos and stream files as they are")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 2), help="ffmpeg processes")
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    tag = a.pc_tag or objindex.pc_tag(a.pc_dir)
    log(f"PC reference: {a.pc_dir} (tag {tag})")
    for need in (objindex.index_path(a.index, "pc", tag),):
        if not os.path.exists(need) and not a.no_remap:
            sys.exit(f"missing {need}: run tools/objindex.py --only pc --pc-dir \"{a.pc_dir}\" --pc-tag {tag}")
    names = a.forge or sorted(n for n in os.listdir(a.dlc_dir) if n.startswith("Data360") and n.endswith(".forge"))
    remap = fields = None
    if not a.no_remap:
        remap = build_remap(a.index, tag)
        with open(a.idfields) as fh:
            fields = {int(k): sorted({o for o, _ in v}) for k, v in json.load(fh)["fields"].items()}
    conv = Converter(Maps(a.objmap), remap, fields)
    if a.wrap_absent:
        pcids = set(json.load(open(a.pc_classes)))
        with open(os.path.join(ROOT, "out", "x360", "classes_tu.json")) as fh:
            cls_names = {int(v["id"], 16): k for k, v in json.load(fh).items()}
        nests = nestmap.load(a.nest)
        conv.nest = nests
        conv.absent = {c for c in cls_names if c not in pcids}
        log(f"wrap-absent: {len(conv.absent)} absent classes, nest data for {len(nests)} objects")
    t = time.time()
    if not a.no_audio:
        snd = audio.Sounds(conv, ROOT, a.index, a.pc_dir, X360_DIR, CACHE_DIR, tag)
        snd.collect(a.dlc_dir, names)
        snd.use_pc_originals()
        snd.convert_rest(a.jobs)
        conv.sounds = snd
    for n in names:
        log(f"{n} -> {pc_name(n)}")
        convert_forge(conv, os.path.join(a.dlc_dir, n), os.path.join(a.out, pc_name(n)))
    if a.wrap_absent:
        with open(os.path.join(a.out, "wrapped_classes.json"), "w") as fh:
            json.dump({f"{c:#010x}": {"name": cls_names.get(c, "?"), "objects": n} for c, n in sorted(conv.wrapped.items())},
                      fh, indent=1)
        with open(os.path.join(a.out, "extents.jsonl"), "w") as fh:
            for r in conv.extents:
                fh.write(json.dumps(r, separators=(",", ":")) + "\n")
        log(f"wrapped {sum(conv.wrapped.values())} objects of {len(conv.wrapped)} classes")
    rep = {"seconds": round(time.time() - t, 1), "stats": dict(conv.stats),
           "left_by_class": {f"{c:#010x}": dict(v) for c, v in sorted(conv.left.items(), key=lambda kv: -sum(kv[1].values()))},
           "remapped_by_class": {f"{c:#010x}": v for c, v in conv.remapped.most_common()},
           "wrapped_by_class": {f"{c:#010x}": n for c, n in conv.wrapped.most_common()},
           "problems": conv.problems}
    with open(os.path.join(a.out, "convert_report.json"), "w") as fh:
        json.dump(rep, fh, indent=1)
    log(json.dumps(rep["stats"]))
    for c, v in list(rep["left_by_class"].items())[:20]:
        log(f"  left {c} {v}")
    for p in conv.problems[:20]:
        log(f"  problem: {p}")


if __name__ == "__main__":
    main(sys.argv[1:])
