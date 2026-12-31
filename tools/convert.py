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
  body       byte-swap map from the runtime trace (tools/research/tracemap.py,
             data/objects.jsonl.xz, keyed by object id + body size)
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
             (tools/research/idfields.py) are rewritten.

  PS3        files of the PS3 version are turned into the form of the 360 first (ps3.py)

  wrapping   (--wrap-absent, default on) objects whose class the PC exe lacks
             (data/tables.json) get a length prefix so the PC loader can skip
             them without a Serialize: objId, classId, u32 len, rest (len bytes).  Top-level
             and nested objects (extents from tools/research/nestmap.py), innermost first, so an
             absent class inside an absent class sits inside its parent's blob.  Writes
             out/pc/wrapped_classes.json and out/pc/extents.jsonl (per top-level object:
             converted body length and nested extents in converted offsets).

Inputs: the DLC's files (--dlc-dir), the PC game (--pc-dir; indexed on the first run, tools/objindex.py) and data/, where
tools/gen_port_data.py keeps the results of tracemap.py, idfields.py and nestmap.py.  Two whispers in the
Ballroom, and from PS3 files three clash sounds, come from out/build/sfx-gaps.zip (tools/sfx_gaps.py); without it they are silent.

Usage: python tools/convert.py [--dlc-dir DIR] [--pc-dir DIR] [--out out/pc] [--forge NAME ...]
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
import datafile
import forge
import objindex
import portdata
import ps3
from convert_handlers import (BLOB, ENTITY, HANDLERS, MESH, mesh_trailer, convert_blobs, convert_env_object,
                              grass_instances, convert_split_blobs, swap_runs, TEXTUREMAP)

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
DLC_DIR = os.path.join(ROOT, "assets", "epilogue")
OUT_DIR = os.path.join(ROOT, "out", "pc")
INDEX_DIR = os.path.join(ROOT, "out", "index")
CACHE_DIR = os.path.join(ROOT, "out", "cache")
PC_DIR = objindex.PC_DIR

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
    """data/objects.jsonl.xz: swap map, nested extents and id fields of every DLC object"""
    def __init__(self):
        self.by_id, self.nest, self.id_fields = {}, {}, {}
        t = time.time()
        for oid, n, m, nest, fields in portdata.lines("objects.jsonl.xz"):
            self.by_id[oid] = (n, m)
            if nest:
                self.nest[oid] = nest
            if fields:
                self.id_fields[oid] = fields
        log(f"objects: {len(self.by_id)} maps ({time.time() - t:.1f}s)")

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
    pc = defaultdict(set)
    for r in objindex.load(index_dir, "pc", tag):
        if "id" in r:
            pc[r["c"], r["name"]].add(r["id"])
    remap = {}
    for c, name, oid in portdata.lines("ids.jsonl.xz"):
        p = pc.get((c, name), ())
        if len(p) == 1 and oid not in p:
            remap[oid] = next(iter(p))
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
        self.ps3 = None                      # ps3.Ids when the files are the PS3's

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
        texture = None
        if self.ps3:
            if cid == TEXTUREMAP:
                texture = ps3.texturemap(body)
                self.stats["texture_" + texture[1]] += 1
            elif cid != audio.SOUNDBAO:
                m = self.maps.by_id.get(oid, (0, None))[1]
                if cid == ps3.LOCALIZATION:
                    self.maps.by_id[oid] = (len(body), m := ps3.localization_map(body))
                body = ps3.to_x360(cid, body, m)
                if m:
                    body = self.ps3.body(cid, body, m, self.id_fields.get(oid, ()))
                size = len(body)
                struct.pack_into("<I", head, 4, size)
        m = self.maps.get(oid, len(body))
        self.stats["objects"] += 1
        snd = self.sounds.override.get(oid) if self.sounds else None
        if snd is not None:
            out = bytearray(snd)
            if oid not in self.sounds.pc_original:
                self.remap_prefix(out)
            if oid in self.sounds.resources:
                out[12:16] = struct.pack("<II", 1, self.sounds.resources[oid][0])
        elif texture:
            out = bytearray(texture[0])
            struct.pack_into("<I", out, 0, oid)
            self.apply_remap(oid, cid, out)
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
                    if left and (n := convert_split_blobs(body, out, m)):
                        left -= n
                        self.stats["blob_split_objects"] += 1
                    if left:
                        self.left[cid]["blob"] += left
            for i in range(0, len(m), 2):
                if m[i] in CODE_NAMES and m[i] != BLOB:
                    self.left[cid][CODE_NAMES[m[i]]] += m[i + 1]
            self.apply_remap(oid, cid, out)
            if cid == MESH:
                mesh_trailer(self, out)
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
        if self.ps3:
            df.objects = [(self.ps3.get(oid), obj) for oid, obj in df.objects]
        objs = [(self.remap.get(oid, oid), self.object(oid, obj)) for oid, obj in df.objects]
        if self.sounds and self.sounds.resources:
            have, objs, old = {oid for oid, _ in objs}, [], objs
            for (oid, _), new in zip(df.objects, old):
                res = self.sounds.resources.get(oid)
                if res and res[0] not in have:
                    have.add(res[0])
                    objs.append(res)
                objs.append(new)
        return write_filedata(df.header, objs)


# ---------------------------------------------------------------- forge writer

META_MAIN = 0x25B  # in GlobalMetaFile, from the start of its header


def pc_name(name: str) -> str:
    if ps3.is_ps3(name):
        name = ps3.x360_name(name)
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
            if conv.ps3 and data[:8] == b"FILEDATA":  # the entry has the id of its main object, by which the game and the loader find it
                data = bytearray(data)
                struct.pack_into("<I", data, 0x187, conv.ps3.get(e.id))
                if e.name == "GlobalMetaFile":  # names the entry that the game loads first
                    main, = struct.unpack_from("<I", data, META_MAIN)
                    if main in {x.id for x in fg.entries}:
                        struct.pack_into("<I", data, META_MAIN, conv.ps3.get(main))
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
            struct.pack_into("<QII", prefix, idx_off + 16 * i, npos, conv.ps3.get(eid) if conv.ps3 else eid, size)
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
    ap.add_argument("--index", default=INDEX_DIR, help="tools/objindex.py output (for the id remap)")
    ap.add_argument("--wrap-absent", action=argparse.BooleanOptionalAction, default=True,
                    help="length-prefix objects of classes the PC exe lacks ")
    ap.add_argument("--cache", default=CACHE_DIR, help="converted sounds and other things that a second run can reuse")
    ap.add_argument("--no-remap", action="store_true")
    ap.add_argument("--no-audio", action="store_true", help="leave SoundBaos and stream files as they are")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 2), help="ffmpeg processes")
    a = ap.parse_args(argv)
    os.makedirs(a.out, exist_ok=True)
    tag = a.pc_tag or objindex.pc_tag(a.pc_dir)
    log(f"PC reference: {a.pc_dir} (tag {tag})")
    if not os.path.exists(objindex.index_path(a.index, "pc", tag)) or not os.path.exists(objindex.sounds_dir(a.index, tag)):
        objindex.main(["--only", "pc", "--pc-dir", a.pc_dir, "--pc-tag", tag, "--out", a.index])
    tables = portdata.tables()
    names = a.forge or sorted(n for n in os.listdir(a.dlc_dir) if n.endswith(".forge") and (n.startswith("Data360") or ps3.is_ps3(n)))
    maps = Maps()
    conv = Converter(maps, None if a.no_remap else build_remap(a.index, tag), maps.id_fields)
    if all(map(ps3.is_ps3, names)):
        conv.ps3 = ps3.Ids()
        log("these are the PS3's files")
    if a.wrap_absent:
        cls_names = {int(c, 16): n for c, n in tables["missing_classes"].items()}
        conv.nest, conv.absent = maps.nest, set(cls_names)
        log(f"wrap-absent: {len(conv.absent)} absent classes, nest data for {len(maps.nest)} objects")
    t = time.time()
    if not a.no_audio:
        snd = audio.Sounds(conv, a.index, a.pc_dir, a.cache, tables["sounds"], tag)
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
    if conv.problems:
        sys.exit(f"{len(conv.problems)} problems, the result is not complete")


if __name__ == "__main__":
    main(sys.argv[1:])
