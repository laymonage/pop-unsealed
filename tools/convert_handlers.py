"""Per-class 360 -> PC conversions that are more than a byte swap (see convert.py).

A handler gets (conv, object id, 360 body, trace map) and returns the PC body.
"""
from __future__ import annotations

import array
import struct

SWAP_CODE = {2: "H", 4: "I", 8: "Q"}
HANDLERS = {}  # class id -> fn(conv, oid, body_be, map) -> PC body bytes


def handler(cid):
    def reg(fn):
        HANDLERS[cid] = fn
        return fn
    return reg


def run_bytes(w, k):
    return w * k if w in SWAP_CODE or w == 1 else k


def runs(m):
    """(offset, width code, count, byte length) for every run of a map."""
    p = 0
    for i in range(0, len(m), 2):
        w, k = m[i], m[i + 1]
        n = run_bytes(w, k)
        yield p, w, k, n
        p += n


def swap_runs(body: bytes, m) -> bytearray:
    """Apply a flat [w, count, ...] run list to a big-endian body."""
    out, p = bytearray(), 0
    for i in range(0, len(m), 2):
        w, k = m[i], m[i + 1]
        if w in SWAP_CODE:
            a = array.array(SWAP_CODE[w])
            a.frombytes(body[p:p + w * k])
            a.byteswap()
            out += a.tobytes()
            p += w * k
        else:
            out += body[p:p + k]
            p += k
    if p != len(body):
        raise ValueError(f"map covers {p} of {len(body)} bytes")
    return out


def swap16(data: bytes) -> bytes:
    a = array.array("H")
    a.frombytes(data[:len(data) & ~1])
    a.byteswap()
    return a.tobytes() + data[len(data) & ~1:]


def swap32(data: bytes) -> bytes:
    a = array.array("I")
    a.frombytes(data[:len(data) & ~3])
    a.byteswap()
    return a.tobytes() + data[len(data) & ~3:]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


# ---------------------------------------------------------------- TextureMap

import x360tex  # noqa: E402

TEXTUREMAP = 0xA2B7E917
TEX_HEAD = 84        # 360-only blob header: D3D resource (7 dwords) + fetch constant (6) + 8 dwords
TEX_TRAILER_PLATFORM = (7776, 32)   # trailer word 1: 360 value -> PC value


@handler(TEXTUREMAP)
def texturemap(conv, oid, body, m):
    """u32[17] (id, class, width, height, depth, format, ?, ?, mips, ...), u8[3],
    u32 0, u32 0x13237fe9, u32 n, blob[n], u32[15].  The 360 blob is an 84-byte
    header + tiled, byte-swapped texels; the PC blob is linear texels, faces
    outermost, then levels."""
    n = be32(body, 79)
    if 83 + n + 60 != len(body):
        raise ValueError(f"TextureMap {oid:#x}: unexpected layout")
    blob = body[83:83 + n]
    d = struct.unpack_from(">20I", blob)
    f = x360tex.Fetch.parse(d[8:14])
    if f.fmt not in x360tex.FORMATS:
        raise ValueError(f"TextureMap {oid:#x}: unsupported 360 format {f.fmt:#x}")
    dim = (d[13] >> 9) & 3
    faces = 6 if dim == 3 else 1
    if dim not in (1, 3):
        raise ValueError(f"TextureMap {oid:#x}: dimension {dim} not supported")
    pixels = x360tex.to_linear(blob[TEX_HEAD:], f, f.mip_max + 1, faces)
    head = swap32(body[:68]) + body[68:71] + struct.pack("<III", be32(body, 71), be32(body, 75), len(pixels))
    tail = bytearray(swap32(body[83 + n:]))
    if struct.unpack_from("<I", tail, 4)[0] == TEX_TRAILER_PLATFORM[0]:
        struct.pack_into("<I", tail, 4, TEX_TRAILER_PLATFORM[1])
    out = head + pixels + bytes(tail)
    conv.stats[f"texture_{x360tex.FORMATS[f.fmt][2]}{'_cube' if faces > 1 else ''}"] += 1
    return out, [4, 17, 1, 3, 4, 3, 1, len(pixels), 4, 15]


# ---------------------------------------------------------------- embedded compiled blobs

# Trace map code 254 marks bytes an ARRAY read copied as an opaque blob.  The
# blobs of interest are embedded Compiled* objects, written as
#   u32 class id, u32 size, size bytes
# with the class id and size swapped by the normal map.
BLOB = 254
BLOB_HANDLERS = {}  # embedded class id -> fn(blob_be) -> blob_le (same length)


def blob_handler(cid):
    def reg(fn):
        BLOB_HANDLERS[cid] = fn
        return fn
    return reg


@blob_handler(0x4368101B)  # CompiledMeshInstance: u32 3, u32 flags, u32 n, u32 n, n bytes of u32 (vertex colours)
def compiled_mesh_instance(blob):
    if len(blob) % 4 or len(blob) < 16 or be32(blob, 8) + 16 != len(blob):
        raise ValueError("CompiledMeshInstance: unexpected layout")
    return swap32(blob)


CM_VERTEX = {  # vertex format (header word 7) -> (stride, swap widths in order)
    1: (40, (4,) * 8 + (1,) * 8),     # skinned: f32/u32 x8, then bone indices + weights (bytes)
    3: (28, (2,) * 4 + (4,) * 5),     # s16x4 position, u32 x5 (packed normal/tangent/uv/colour)
    9: (12, (2,) * 4 + (4,)),
}


def swap_struct_array(data: bytes, widths) -> bytes:
    """Swap an array of structs whose fields have the given widths."""
    stride = sum(widths)
    if len(data) % stride:
        raise ValueError(f"{len(data)} bytes is not a multiple of stride {stride}")
    fmt = "".join({1: "B", 2: "H", 4: "I"}[w] for w in widths) * (len(data) // stride)
    return struct.pack("<" + fmt, *struct.unpack(">" + fmt, data))


def vertex_ranges(out: bytearray, at: int, na: int, indices):
    """The first nA draw groups (little-endian, at `at`) get a vertex range that holds all their vertices: the PC passes it to
    DrawIndexedPrimitive (0x48DE30). In some meshes the 360's first vertex is too low, mostly 0. The PC's main game has the lowest index
    there in all 135 such groups, and the 360's value in the 16,937 others and in all B groups, wrong or not. Five meshes of the DLC also
    count too few vertices, which no mesh of the main game does: they get the count that D3D9 asks for."""
    changed = 0
    for g in range(at, at + 24 * na, 24):
        _, first, count, start, tris = struct.unpack_from("<5I", out, g)
        used = indices[start:start + 3 * tris]
        if not used:
            continue
        low, high = min(used), max(used)
        if low < first or high >= first + count:
            struct.pack_into("<2I", out, g + 4, low, max(count, high - low + 1))
            changed += 1
    return changed


@blob_handler(0xFC9E1595)
def compiled_mesh(blob):
    """CompiledMesh (inside Mesh):
      u32[11] header: 4, stride, vbytes, ibytes, 0, 0, index32, vfmt, nA, nB, ?
      vertices (vbytes, struct per CM_VERTEX[vfmt]), indices (u16, or u32 if index32)
      tail: (nA + nB) primitive groups of u32[6]
              (type 4, first vertex, vertex count, start index, triangle count, ?;
               the B groups' last word is uninitialised on both platforms)
            nA records: u8 3, u8, u8 n, u8, u8, u16, n bytes (bone palette)
            then uninitialised bytes up to 64 * nA + 24 * nB, copied.
    The vertex ranges of the A groups are corrected, see vertex_ranges.
    Verified byte-exact on 381 paired base-game meshes (excluding the junk)."""
    h = struct.unpack_from(">11I", blob)
    stride, vb, ib, idx32, vfmt, na, nb = h[1], h[2], h[3], h[6], h[7], h[8], h[9]
    if h[0] != 4 or vfmt not in CM_VERTEX or CM_VERTEX[vfmt][0] != stride:
        raise ValueError(f"CompiledMesh: unexpected header {h}")
    tail_at = 44 + vb + ib
    if len(blob) - tail_at != 64 * na + 24 * nb:
        raise ValueError(f"CompiledMesh: tail {len(blob) - tail_at} bytes, expected {64 * na + 24 * nb}")
    out = bytearray(blob)
    out[:44] = swap32(blob[:44])
    out[44:44 + vb] = swap_struct_array(blob[44:44 + vb], CM_VERTEX[vfmt][1])
    ix = blob[44 + vb:tail_at]
    out[44 + vb:tail_at] = swap32(ix) if idx32 else swap16(ix)
    p = tail_at + 24 * (na + nb)
    out[tail_at:p] = swap32(blob[tail_at:p])
    vertex_ranges(out, tail_at, na, memoryview(out)[44 + vb:tail_at].cast("I" if idx32 else "H"))
    for _ in range(na):
        if blob[p] != 3:
            raise ValueError(f"CompiledMesh: record tag {blob[p]} at tail +{p - tail_at}")
        out[p + 5], out[p + 6] = blob[p + 6], blob[p + 5]
        p += 7 + blob[p + 2]
    if p > len(blob):
        raise ValueError("CompiledMesh: records overrun the tail")
    return bytes(out)


def blob_handled(body, p, n):
    """True for a blob run that convert_blobs converts (a known embedded class, or CompiledMeshInstance data)."""
    if p >= 24 and be32(body, p - 24) == 0x4368101B and be32(body, p - 20) == n + 16 and be32(body, p - 8) == n:
        return True
    return p >= 8 and be32(body, p - 8) in BLOB_HANDLERS and be32(body, p - 4) == n


def convert_blobs(conv, cid, body, out: bytearray, m):
    """Convert embedded Compiled* blobs in place; returns bytes left unconverted."""
    left = 0
    for p, w, k, n in runs(m):
        if w != BLOB:
            continue
        inner = be32(body, p - 8) if p >= 8 else None
        if (p >= 24 and be32(body, p - 24) == 0x4368101B and be32(body, p - 20) == n + 16
                and be32(body, p - 8) == n):
            # CompiledMeshInstance whose 16-byte header the map already swapped
            out[p:p + n] = swap32(body[p:p + n])
            conv.stats["blob_0x4368101b_data"] += 1
            continue
        fn = BLOB_HANDLERS.get(inner)
        if fn is None or be32(body, p - 4) != n:
            left += n
            conv.stats[f"blob_left_{inner:#010x}" if inner is not None and be32(body, p - 4) == n else "blob_left_other"] += n
            continue
        out[p:p + n] = fn(body[p:p + n])
        conv.stats[f"blob_{inner:#010x}"] += 1
    return left


# ---------------------------------------------------------------- grass

GRASSPATTERN, COMPILED_GRASS = 0xBDD96F63, 0x2E8A24B5
ENTITY = 0x0984415E
PLATFORM_MARKER = (7776, 32)  # u32 after a u32 1 at the end of the body: 360 value -> PC value (as TextureMap, Mesh)


MESH = 0x415D9568


def mesh_trailer(conv, out: bytearray):
    """A Mesh ends with u32 4, the platform marker (7776 -> 32), u32 n, n material ids. No reader of the marker was found on the PC."""
    p = out.rfind(struct.pack("<II", 4, PLATFORM_MARKER[0]))
    if p < 0 or p + 12 > len(out) or p + 12 + 4 * struct.unpack_from("<I", out, p + 8)[0] != len(out):
        conv.stats["mesh_trailer_missing"] += 1
        return
    struct.pack_into("<I", out, p + 4, PLATFORM_MARKER[1])
    conv.stats["mesh_trailer"] += 1


@handler(GRASSPATTERN)
def grass_pattern(conv, oid, body, m):
    """GrassPattern: the tracer saw the embedded CompiledGrassPattern as a byte array (u32 class id, u32 size, then size
    bytes): u32 1, u32 n, u32 d, u32 12, u32 4nd, u32 4nd, then n vertices of d u32s (floats and one packed colour, so a
    u32 swap). The PC reads the same layout (0x490E70 copies 4nd bytes into a vertex buffer); left big-endian, the size
    is garbage and loading DLC_07 crashed. The body ends with u32 1, u32 7776 -> 1, 32 as in the base game's grass."""
    out = swap_runs(body, m)
    for p, w, k, n in runs(m):
        if w != 1 or n < 24 or p < 8 or be32(body, p - 8) != COMPILED_GRASS or be32(body, p - 4) != n:
            continue
        ver, cnt, dw, x, size, size2 = struct.unpack_from(">6I", body, p)
        if ver != 1 or size != size2 or size != 4 * cnt * dw or n != 24 + size:
            raise ValueError(f"{oid:#x}: CompiledGrassPattern header {ver, cnt, dw, x, size, size2} for {n} bytes")
        out[p:p + n] = swap32(body[p:p + n])
        conv.stats["blob_compiled_grass"] += 1
    if len(out) >= 8 and struct.unpack_from("<II", out, len(out) - 8) == (1, PLATFORM_MARKER[0]):
        struct.pack_into("<I", out, len(out) - 4, PLATFORM_MARKER[1])
    return bytes(out), m


COMPILED_GRASS_INSTANCE = 0xF3B66E22


def grass_records(b: bytes):
    """CompiledGrassInstance: (start, vertices, indices, end) of every record, as offsets"""
    ver, nrec, nbytes, first = struct.unpack_from(">4I", b, 0)
    if ver != 2 or nbytes != len(b) - 12 or nrec == 0:
        raise ValueError(f"CompiledGrassInstance header {ver, nrec, nbytes} for {len(b)} bytes")
    starts, p = [], 12
    for r in range(nrec):
        starts.append(p)
        if r + 1 < nrec:  # the next record starts with the same first word and has the same marker at +12
            q = p + 112
            while q + 16 <= len(b) and not (be32(b, q) == first and be32(b, q + 12) == be32(b, p + 12)):
                q += 4
            p = q
    starts.append(len(b))
    out = []
    for r in range(nrec):
        s, e = starts[r], starts[r + 1]
        ib = be32(b, s + 16)
        vs, ve = s + 112, e - ib
        if ve < vs or (ve - vs) % 12 or ib % 8:
            raise ValueError(f"CompiledGrassInstance record {r}: {ve - vs} vertex bytes, {ib} index bytes")
        out.append((s, vs, ve, e))
    return out


def convert_grass_instance(b: bytes) -> bytes:
    """CompiledGrassInstance (inside an Entity's GrassInstanceData), traced as a byte array:
      u32 2, u32 nrec, u32 bytes (= blob size - 12), then nrec records:
      112-byte header of u32/f32 (+0 a value shared by all records, +12 a marker shared too, +16 index bytes),
      vertices {u32, 2 x f16, u32 packed colour}, then 16-bit indices.
    The 360 draws quads; the PC gets triangles (q3, q1, q2, q3, q0, q1), so the index bytes grow by half. Checked on 4
    base-game pairs (LR3, HC6): same length; left are a float per record header (+8, a bound, within 0.5%) and 20% of
    the f16 pairs, which the PC cooked differently (e.g. 0.64, 0.32 vs 0.36, 0.71) - kept from the 360."""
    records = grass_records(b)
    out = bytearray(struct.pack("<3I", 2, len(records), 0))
    for s, vs, ve, e in records:
        ib = e - ve
        head = bytearray(swap32(b[s:vs]))
        struct.pack_into("<I", head, 16, ib * 3 // 2)
        out += head
        for v in range(vs, ve, 12):
            out += b[v:v + 4][::-1] + b[v + 4:v + 6][::-1] + b[v + 6:v + 8][::-1] + b[v + 8:v + 12][::-1]
        idx = struct.unpack_from(">%dH" % (ib // 2), b, ve)
        tri = []
        for i in range(0, len(idx), 4):
            q = idx[i:i + 4]
            tri += (q[3], q[1], q[2], q[3], q[0], q[1])
        out += struct.pack("<%dH" % len(tri), *tri)
    struct.pack_into("<I", out, 8, len(out) - 12)
    return bytes(out)


def grass_instances(conv, body, out: bytearray, m) -> bytearray:
    """Entity: converts each CompiledGrassInstance byte array (u32 class id, u32 size before it; the size is rewritten)
    and the platform marker after it (u32 2, u32 7776 -> 2, 32, as in the base game). Offsets after the first one move,
    so this runs last."""
    found = [(p, n) for p, w, k, n in runs(m)
             if w == 1 and n >= 16 and p >= 8 and be32(body, p - 8) == COMPILED_GRASS_INSTANCE and be32(body, p - 4) == n]
    for p, n in reversed(found):
        new = convert_grass_instance(body[p:p + n])
        tail = out[p + n:]
        if len(tail) >= 8 and struct.unpack_from("<II", tail) == (2, PLATFORM_MARKER[0]):
            struct.pack_into("<I", tail, 4, PLATFORM_MARKER[1])
        out = out[:p - 4] + struct.pack("<I", len(new)) + new + tail
        conv.stats["blob_compiled_grass_instance"] += 1
    return out


# ---------------------------------------------------------------- blobs split by the map

# Some embedded CompiledMesh / CompiledMeshInstance objects were traced as many small reads, so the map splits them and
# convert_blobs does not see them; the parts marked as blobs stayed big-endian. Known cases:
#   * the Hammam's rising goo (OB6_GOO_ChallengeGooRising, Mesh and Entity): nearly everything; the Mesh was a black square.
#   * the last draw groups of a mesh: ACT_King_Cor_body 787b4189, GFX_Ground_Rock_Explosion 9debeab8, GFX_TreeExplosion
#     53ba40e1. In about 85 other meshes only an uninitialised word of the last groups is affected.
#   * the vertex colours of Prince_Sword 1e6bc1cd and of the footprints 8b6e32d0 (Entity).
# Checked against the PC base game's copies: all draw groups of the two debris meshes are the same; the sword differs in one byte
# per vertex colour (ff / fe) instead of four; the goo's Mesh in 36 bytes instead of 181,796.
MESH = 0x415D9568


def convert_split_blobs(body, out: bytearray, m) -> int:
    """Converts these objects in place; returns the number of blob bytes covered."""
    blobs = [(p, n) for p, w, k, n in runs(m) if w == BLOB]
    done = 0
    for tag, fn in BLOB_HANDLERS.items():
        p = -1
        while (p := body.find(struct.pack(">I", tag), p + 1)) >= 0:
            if p + 8 > len(body) or p + 8 + (n := be32(body, p + 4)) > len(body):
                continue
            q = p + 8
            parts = [(s, k) for s, k in blobs if q <= s and s + k <= q + n and not blob_handled(body, s, k)]
            if parts:
                out[q:q + n] = fn(body[q:q + n])
                done += sum(k for _, k in parts)
    return done


# ---------------------------------------------------------------- baked geometry blob (EnvironmentMesh, ...)

# A length-prefixed byte array (the 360 serializer reads it raw) holding baked static geometry:
#   360: u32 L, then [u32 1, n, m, L-16]
#   PC : u32 L+4n, then [u32 2, n, m, L-16+4n]
# followed by n sub-mesh records (u32[4]), m buffer records (u32[3] = vertex bytes, 0, index bytes),
# n (start vertex, start index) pairs (PC: triples (v, i, v)), per buffer the vertices
# (32 bytes: s16 x4, u32 x6) and the u16 indices.  Everything is plain 16/32-bit swapping apart
# from the two sub-mesh table changes.  Following the blob, the object ends with u32 1, u32 7776
# (PC: 2, 32), the same platform marker as at the end of Mesh and TextureMap.
# Verified on the 479 paired EnvironmentMesh base objects; PC differs from the swapped 360 data in
# 224 of ~130k vertices by one float mantissa bit (cooking noise).
ENV_VERTEX = (2,) * 4 + (4,) * 6


def blob_header(body, p, k):
    """(n, m) when body[p:p+k] is a version-1 baked blob preceded by its own length."""
    if k < 20 or k % 4 or p < 4 or be32(body, p - 4) != k:
        return None
    ver, n, m, dl = struct.unpack_from(">4I", body, p)
    return (n, m) if ver == 1 and dl == k - 16 and 0 < n < 5000 and 0 < m < 64 else None


def env_blob_at(body, p, k):
    """True for the sub-mesh geometry layout (EnvironmentMesh), see above."""
    h = blob_header(body, p, k)
    if not h or k < 16 + 24 * h[0] + 12 * h[1]:
        return False
    n, m = h
    bufs = struct.unpack_from(">%dI" % (3 * m), body, p + 16 + 16 * n)
    return k == 16 + 24 * n + 12 * m + sum(bufs[0::3]) + sum(bufs[2::3]) and all(v % 32 == 0 for v in bufs[0::3])


def convert_env_blob(b: bytes) -> bytes:
    ver, n, m, dl = struct.unpack_from(">4I", b)
    p = 16
    out = bytearray(struct.pack("<4I", 2, n, m, dl + 4 * n))
    out += swap32(b[p:p + 16 * n + 12 * m])
    bufs = struct.unpack_from(">%dI" % (3 * m), b, p + 16 * n)
    p += 16 * n + 12 * m
    for i in range(n):
        v, ix = struct.unpack_from(">2I", b, p + 8 * i)
        out += struct.pack("<3I", v, ix, v)
    p += 8 * n
    for j in range(m):
        vb, ib = bufs[3 * j], bufs[3 * j + 2]
        out += swap_struct_array(b[p:p + vb], ENV_VERTEX)
        out += swap16(b[p + vb:p + vb + ib])
        p += vb + ib
    if p != len(b):
        raise ValueError(f"env blob: {len(b) - p} bytes left")
    return bytes(out)


def convert_env_object(body, m):
    """-> PC body, or None when the object has no baked blob.  Two kinds (see above): the
    EnvironmentMesh geometry (version 1 -> 2, sub-mesh tables grow) and the per-vertex
    data stored in the Entity using it (same header, only u32 swapped; the PC keeps version 1)."""
    r = list(runs(m))
    for idx, (p, w, k, n) in enumerate(r):
        if w == 1 and blob_header(body, p, k):
            break
    else:
        return None
    env = env_blob_at(body, p, k)
    # u32 fields the tracer saw as 'copied' (ids/hashes) are plain u32s
    mp = []
    for i in range(0, 2 * idx, 2):
        mp += [4, 1] if (m[i] == 255 and m[i + 1] == 4) else [m[i], m[i + 1]]
    pre = swap_runs(body[:p], mp)
    blob = convert_env_blob(body[p:p + k]) if env else swap32(body[p:p + k])
    struct.pack_into("<I", pre, p - 4, len(blob))
    post = bytearray(swap_runs(body[p + k:], m[2 * (idx + 1):]))
    if len(post) >= 8 and struct.unpack_from("<II", post) == (1, 7776):
        struct.pack_into("<II", post, 0, 2 if env else 1, 32)
    return bytes(pre) + blob + bytes(post)
