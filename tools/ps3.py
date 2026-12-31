"""The PS3 version of the Epilogue: turns its objects into the form that the Xbox 360 has, so that convert.py can go on as usual.

Both are big-endian with the same fields. What differs (notes/ps3.md has how that was checked):
  colours       a colour's bytes are rotated by one: 360 a b c d, PS3 b c d a. In Mesh, CompiledMeshInstance, grass, baked geometry.
  normals       packed normals and tangents have the PC's byte order.
  Mesh          CompiledMesh: header word 5 = size of an extra block between vertices and indices, the positions again
                (8 bytes per vertex), dropped here. The draw groups have another number for triangles. EnvironmentMesh: the same block, after the indices.
  TextureMap    linear instead of tiled and with another header; this goes straight to the PC's form (texturemap).
  the mark      after compiled data: 0x00240001 instead of 7776 (textures also have 7 instead of 2 before it).
  object ids    generated ones differ (data/ps3_ids.json.xz, tools/research/ps3_ids.py). They get the 360's, so that the tables in
                data/ fit and saved games work with the files of either version.
"""
from __future__ import annotations

import array
import json
import lzma
import os
import re
import struct

import portdata
from convert_handlers import COMPILED_GRASS, COMPILED_GRASS_INSTANCE, blob_header, env_blob_at, grass_records, runs

MARK, X360_MARK = 0x00240001, 7776
COMPILED_MESH, MESH_INSTANCE = 0xFC9E1595, 0x4368101B
MESH, ENTITY, TEXTUREMAP = 0x415D9568, 0x0984415E, 0xA2B7E917
GRASSPATTERN, ENVMESH, FIGHT = 0xBDD96F63, 0x18D5B3F8, 0x3F742D26
SOUNDBAO, LOCALIZATION, ANIMATION = 0xD8295DCB, 0x6E3C9C6F, 0x0FA3067F
MARKED = (MESH, ENTITY, GRASSPATTERN, ENVMESH, FIGHT)  # elsewhere 0x00240001 is two other fields
NORMALS = {1: (12, 16, 20), 3: (8, 12), 9: (8,)}  # vertex format -> offsets of the packed normals and tangents
COLOURS = {1: (), 3: (16,), 9: ()}
TEX_HEAD = 80
TEX_PAD = 512  # up to this many bytes at the end are not initialized
# format byte (without 0x20 = linear, 0x40 = not normalized) -> (block size in texels, bytes per block, name)
TEX_FORMATS = {0x81: (1, 1, "8"), 0x85: (1, 4, "8_8_8_8"), 0x86: (4, 8, "DXT1"), 0x87: (4, 16, "DXT2_3"), 0x88: (4, 16, "DXT4_5")}
TEX_REMAP = {0x81: 0x02FF, 0x85: 0xAA1B}  # order of the channels; 0x85 with this one has them as the PC does


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def reverse_words(b: bytearray, start, stride, count):
    """Turns the bytes of the u32 at start, start + stride, ... around."""
    end = start + stride * count
    b[start:end:stride], b[start + 3:end:stride] = b[start + 3:end:stride], b[start:end:stride]
    b[start + 1:end:stride], b[start + 2:end:stride] = b[start + 2:end:stride], b[start + 1:end:stride]


def unrotate(b: bytearray, start, stride, count):
    """Colours: PS3 b c d a -> 360 a b c d."""
    end = start + stride * count
    x, y, z, a = (b[start + i:end:stride] for i in range(4))
    b[start:end:stride], b[start + 1:end:stride], b[start + 2:end:stride], b[start + 3:end:stride] = a, x, y, z


def compiled_mesh(blob: bytes) -> bytes:
    h = struct.unpack_from(">11I", blob)
    stride, vb, extra, vfmt = h[1], h[2], h[5], h[7]
    if h[0] != 4 or h[4] or vfmt not in NORMALS or extra not in (0, 8 * (vb // stride)):
        raise ValueError(f"PS3 CompiledMesh: unexpected header {h}")
    out = bytearray(blob[:44 + vb] + blob[44 + vb + extra:])
    struct.pack_into(">I", out, 20, 0)
    struct.pack_into(">I", out, 40, h[10] - extra)
    for g in range(h[8] + h[9]):  # draw groups: a list of triangles is 5 here, 4 on the 360 and the PC (where 5 is a strip)
        at = 44 + vb + h[3] + 24 * g
        if be32(out, at) != 5:
            raise ValueError(f"PS3 CompiledMesh: primitive type {be32(out, at)}")
        struct.pack_into(">I", out, at, 4)
    for f in NORMALS[vfmt]:
        reverse_words(out, 44 + f, stride, vb // stride)
    for f in COLOURS[vfmt]:
        unrotate(out, 44 + f, stride, vb // stride)
    return bytes(out)


def mesh_instance(blob: bytes) -> bytes:
    n = be32(blob, 8)
    if len(blob) != n + 16 or n % 4:
        raise ValueError("PS3 CompiledMeshInstance: unexpected layout")
    out = bytearray(blob)
    if n:
        unrotate(out, 16, 4, n // 4)
    return bytes(out)


def embedded(body: bytes, tag: int):
    """Offsets and sizes of the embedded objects {u32 class, u32 size, data} of this class."""
    sig, p = struct.pack(">I", tag), -1
    while (p := body.find(sig, p + 1)) >= 0:
        if p + 8 <= len(body) and p + 8 + (n := be32(body, p + 4)) <= len(body) and n >= 16:
            yield p + 8, n


def localization_map(body: bytes) -> list:
    """Swap map of a LocalizationPackage: u32[4] (the last: number of texts), then {u8, u32[4] (the last: length), u16[length + 1]}.
    Five languages have other texts than on the 360, so the 360's maps do not fit."""
    m, p = [4, 4], 16
    for _ in range(be32(body, 12)):
        n = be32(body, p + 13) + 1
        m += [1, 1, 4, 4, 2, n]
        p += 17 + 2 * n
    if p != len(body):
        m += [1, len(body) - p]
    return m


def environment_mesh(body: bytes) -> bytes:
    """The baked geometry (convert_handlers.convert_env_blob) without the positions that follow the indices of each buffer."""
    for p in range(4, len(body) - 20):
        k = be32(body, p - 4)
        if p + k <= len(body) and (h := blob_header(body, p, k)):
            break
    else:
        raise ValueError("PS3 EnvironmentMesh: no geometry")
    n, m = h
    at = p + 16 + 16 * n
    bufs = list(struct.unpack_from(f">{3 * m}I", body, at))
    out, q = bytearray(), at + 12 * m + 8 * n
    table = body[at + 12 * m:q]
    for j in range(m):
        vb, extra, ib = bufs[3 * j:3 * j + 3]
        if extra not in (0, vb // 4):
            raise ValueError("PS3 EnvironmentMesh: unexpected buffer")
        part = bytearray(body[q:q + vb + ib])
        for f in (8, 12):
            reverse_words(part, f, 32, vb // 32)
        unrotate(part, 16, 32, vb // 32)
        out += part
        bufs[3 * j + 1] = 0
        q += vb + ib + extra
    if q != p + k:
        raise ValueError(f"PS3 EnvironmentMesh: {p + k - q} bytes left")
    blob = body[p + 16:at] + struct.pack(f">{3 * m}I", *bufs) + table + out
    return body[:p - 4] + struct.pack(">5I", len(blob) + 16, 1, n, m, len(blob)) + blob + body[p + k:]


def entity(body: bytearray, m):
    """Grass and the colours for baked geometry; m: the 360's swap map"""
    for p, w, k, n in runs(m):
        if w != 1:
            continue
        if n >= 16 and p >= 8 and be32(body, p - 8) == COMPILED_GRASS_INSTANCE and be32(body, p - 4) == n:
            for _, vs, ve, _ in grass_records(body[p:p + n]):
                unrotate(body, p + vs + 8, 12, (ve - vs) // 12)
        elif (h := blob_header(body, p, n)) and not env_blob_at(body, p, n):
            at = p + 16 + 4 * h[1]  # a size for each buffer, then the colours
            if sum(struct.unpack_from(f">{h[1]}I", body, p + 16)) != p + n - at:
                raise ValueError("PS3 Entity: baked colours with an unexpected layout")
            unrotate(body, at, 4, (p + n - at) // 4)


def to_x360(cid: int, body: bytes, m) -> bytes:
    """Body of a PS3 object as the 360 has it, but for ids. Textures and sounds stay as they are. m: the 360's swap map or None"""
    if cid == MESH:
        for p, n in reversed(list(embedded(body, COMPILED_MESH))):
            new = compiled_mesh(body[p:p + n])
            body = body[:p - 4] + struct.pack(">I", len(new)) + new + body[p + n:]
    elif cid == ENVMESH:
        body = environment_mesh(body)
    elif cid in (ENTITY, FIGHT):
        body = bytearray(body)
        for p, n in embedded(body, MESH_INSTANCE):
            if be32(body, p) == 3 and be32(body, p + 8) == n - 16:
                body[p:p + n] = mesh_instance(body[p:p + n])
        if m:
            entity(body, m)
    elif cid == GRASSPATTERN:
        body = bytearray(body)
        for p, n in embedded(body, COMPILED_GRASS):
            _, count, stride = struct.unpack_from(">3I", body, p)  # four vertices each
            if n != 24 + 4 * count * stride:
                raise ValueError("PS3 CompiledGrassPattern: unexpected layout")
            unrotate(body, p + 24 + 8, stride, 4 * count)
    if cid in MARKED:
        for k in (1, 2, 3, 4):
            body = body.replace(struct.pack(">2I", k, MARK), struct.pack(">2I", k, X360_MARK))
    return bytes(body)


def is_ps3(name: str) -> bool:
    return name.lower().startswith("dataps3")


def x360_name(name: str) -> str:
    """dataps3_dlcworld.forge -> Data360_DLCWorld.forge"""
    names = {n.lower(): n for n in portdata.tables()["dlc_files"]}
    return names[name.lower().replace("dataps3", "data360", 1)]


class Ids:
    """Object ids of the PS3 -> those of the 360 (data/ps3_ids.json.xz)
    blocks  the ids that were generated for nested objects: id >> 14 changes, the low 14 bits stay. Replaced wherever they occur.
    ids     single ids, replaced in every u32 field
    fields  single ids that are also something else (a float, mostly): replaced only where the game reads an id"""
    def __init__(self, table=None):
        if table is None:
            with lzma.open(os.path.join(portdata.DIR, "ps3_ids.json.xz"), "rt") as fh:
                table = json.load(fh)
        self.blocks, self.ids, self.fields = dict(table["blocks"]), dict(table["ids"]), dict(table["fields"])
        # the blocks as little-endian bytes, low 14 bits, then the rest; in the graphs they follow one of these bytes
        block = (b"(?:" + b"|".join(b"(?s:.)[" + b"".join(b"\\x%02x" % (x | (k & 3) << 6) for x in range(64)) + b"]" +
                                           re.escape(struct.pack("<H", k >> 2)) for k in sorted(self.blocks)) + b")")
        self.little = re.compile(b"(?<=[\x0e\x15\x35\x41])" + block)

    def get(self, v, field=True):
        if v in self.ids:
            return self.ids[v]
        if field and v in self.fields:
            return self.fields[v]
        b = self.blocks.get(v >> 14)
        return v if b is None else b << 14 | v & 0x3FFF

    def body(self, cid: int, body: bytes, m, fields=()) -> bytes:
        """All ids in a body, m: its swap map, fields: where the game reads ids. In runs of bytes are little-endian objects (graphs), on
        the 360 too."""
        out = bytearray(body)
        blocks = self.blocks if cid != ANIMATION else ()  # these have none, but numbers that look like it
        for p, w, k, n in runs(m):
            if w == 4:
                a = array.array("I", body[p:p + n])
                a.byteswap()
                for i, v in enumerate(a):
                    if v in self.ids or v >> 14 in blocks:
                        struct.pack_into(">I", out, p + 4 * i, self.get(v))
            elif w == 1 and n >= 4 and blocks:
                for x in self.little.finditer(body, p, p + n):
                    struct.pack_into("<I", out, x.start(), self.get(struct.unpack("<I", x.group())[0]))
        for p in (0, *fields):
            struct.pack_into(">I", out, p, self.get(be32(body, p)))
        return bytes(out)


def texturemap(body: bytes):
    """-> (PC body, name of the format). u32[17], u8[3], u32 0, u32 0x13237fe9, u32 n, blob[n], u32[15]. The blob: u32 7, u8 format,
    u8 levels, u8 dimension, u8 cube, u32 remap, u16 width, u16 height, ... up to 80 bytes, then per face all levels."""
    n = be32(body, 79)
    if 83 + n + 60 != len(body):
        raise ValueError("PS3 TextureMap: unexpected layout")
    blob = body[83:83 + n]
    kind, fmt, levels, dim, cube, remap, w, h = struct.unpack_from(">IBBBBIHH", blob)
    if kind != 7 or fmt not in TEX_FORMATS or dim != 2 or remap != TEX_REMAP.get(fmt, 0xAAE4):
        raise ValueError(f"PS3 TextureMap: header {blob[:16].hex()} not supported")
    block, size, name = TEX_FORMATS[fmt]
    out, p = bytearray(), TEX_HEAD
    for _ in range(6 if cube else 1):
        for lv in range(levels):
            lw, lh = max(1, w >> lv), max(1, h >> lv)
            k = ((lw + block - 1) // block) * ((lh + block - 1) // block) * size
            d = blob[p:p + k]
            if len(d) != k:
                raise ValueError("PS3 TextureMap: too short")
            out += d
            p += k
    if n - p >= TEX_PAD:
        raise ValueError(f"PS3 TextureMap: {n - p} bytes left")
    words = lambda b: struct.pack("<%dI" % (len(b) // 4), *struct.unpack(">%dI" % (len(b) // 4), b))
    tail = bytearray(words(body[83 + n:]))
    if struct.unpack_from("<2I", tail) != (7, MARK):
        raise ValueError("PS3 TextureMap: no platform mark")
    struct.pack_into("<2I", tail, 0, 2, 32)
    return words(body[:68]) + body[68:71] + struct.pack("<III", be32(body, 71), be32(body, 75), len(out)) + bytes(out) + bytes(tail), name + ("_cube" if cube else "")
