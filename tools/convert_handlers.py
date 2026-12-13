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


@blob_handler(0xFC9E1595)
def compiled_mesh(blob):
    """CompiledMesh (inside Mesh):
      u32[11] header: 4, stride, vbytes, ibytes, 0, 0, index32, vfmt, nA, nB, ?
      vertices (vbytes, struct per CM_VERTEX[vfmt]), indices (u16, or u32 if index32)
      tail: (nA + nB) primitive groups of u32[6]
              (type 4, base vertex, vertex count, start index, triangle count, ?;
               the B groups' last word is uninitialised on both platforms)
            nA records: u8 3, u8, u8 n, u8, u8, u16, n bytes (bone palette)
            then uninitialised bytes up to 64 * nA + 24 * nB, copied.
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
    for _ in range(na):
        if blob[p] != 3:
            raise ValueError(f"CompiledMesh: record tag {blob[p]} at tail +{p - tail_at}")
        out[p + 5], out[p + 6] = blob[p + 6], blob[p + 5]
        p += 7 + blob[p + 2]
    if p > len(blob):
        raise ValueError("CompiledMesh: records overrun the tail")
    return bytes(out)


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
