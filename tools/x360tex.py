"""Xbox 360 texture layout -> linear (PC / D3D9) layout.

The 360 stores 2D textures tiled in 32x32-block macro tiles (blocks are 4x4
texels for DXT formats, single texels otherwise) and byte-swapped by the
fetch constant's endian mode (1 = 8in16, 2 = 8in32).  Mip levels after the
base live at the mip address; once a level is 16 texels or less in its
smaller dimension it and all smaller levels share one packed tile.

Fetch constant fields used (dwords 0-5, see Xenia's xe_gpu_texture_fetch_t):
  d0: tiled bit 31, pitch bits 22-30 (in 32-texel units)
  d1: format bits 0-5, endian bits 6-7, base address bits 12-31 (4K pages)
  d2: width-1 bits 0-12, height-1 bits 13-25
  d4: mip_min bits 2-5, mip_max bits 6-9
  d5: dimension bits 9-10, packed_mips bit 11, mip address bits 12-31
"""
from __future__ import annotations

import struct
from dataclasses import dataclass
from functools import lru_cache

# 360 GPU format -> (block size in texels, bytes per block, name)
FORMATS = {
    0x02: (1, 1, "8"),
    0x06: (1, 4, "8_8_8_8"),
    0x12: (4, 8, "DXT1"),
    0x13: (4, 16, "DXT2_3"),
    0x14: (4, 16, "DXT4_5"),
    0x31: (4, 16, "DXN"),
    0x3B: (4, 8, "DXT3A"),
    0x3C: (4, 8, "DXT5A"),
}


@dataclass
class Fetch:
    tiled: bool
    pitch: int        # texels
    fmt: int
    endian: int
    width: int
    height: int
    mip_min: int
    mip_max: int
    packed: bool
    base_addr: int
    mip_addr: int

    @classmethod
    def parse(cls, d):
        return cls(
            tiled=bool(d[0] >> 31),
            pitch=((d[0] >> 22) & 0x1FF) * 32,
            fmt=d[1] & 0x3F,
            endian=(d[1] >> 6) & 3,
            width=(d[2] & 0x1FFF) + 1,
            height=((d[2] >> 13) & 0x1FFF) + 1,
            mip_min=(d[4] >> 2) & 0xF,
            mip_max=(d[4] >> 6) & 0xF,
            packed=bool((d[5] >> 11) & 1),
            base_addr=(d[1] >> 12) << 12,
            mip_addr=(d[5] >> 12) << 12,
        )


def tiled_offset(x: int, y: int, width: int, log_bpp: int) -> int:
    """Byte offset of block (x, y) in a tiled surface `width` blocks wide
    (XGAddress2DTiledOffset)."""
    aligned_width = (width + 31) & ~31
    macro = ((x >> 5) + (y >> 5) * (aligned_width >> 5)) << (log_bpp + 7)
    micro = ((x & 7) + ((y & 6) << 2)) << log_bpp
    offset = macro + ((micro & ~15) << 1) + (micro & 15) + ((y & 8) << (3 + log_bpp)) + ((y & 1) << 4)
    return (((offset & ~511) << 3) + ((offset & 448) << 2) + (offset & 63)
            + ((y & 16) << 7) + (((((y & 8) >> 2) + (x >> 3)) & 3) << 6))


@lru_cache(maxsize=256)
def offsets(bw: int, bh: int, pitch_blocks: int, bpb: int, ox: int = 0, oy: int = 0):
    """Tiled byte offsets of the bw x bh blocks of a level, row-major, for a
    surface pitch_blocks wide, starting at block (ox, oy)."""
    log_bpp = bpb.bit_length() - 1
    return tuple(tiled_offset(ox + x, oy + y, pitch_blocks, log_bpp) for y in range(bh) for x in range(bw))


def swap(data: bytes, endian: int) -> bytes:
    import array
    if endian == 0:
        return data
    a = array.array("H" if endian == 1 else "I")
    n = len(data) // a.itemsize * a.itemsize
    a.frombytes(data[:n])
    a.byteswap()
    return a.tobytes() + data[n:]


def level_dims(f: Fetch, level: int, block: int):
    w = max(1, f.width >> level)
    h = max(1, f.height >> level)
    return w, h, (w + block - 1) // block, (h + block - 1) // block


def log2_ceil(v: int) -> int:
    return max(v - 1, 0).bit_length()


def packed_mip_offset(width: int, height: int, level: int):
    """Texel offset of `level` inside the packed mip tail, or None if the level
    is not packed (Xenia texture_util GetPackedMipOffset).  width/height are
    the base level's."""
    lw, lh = log2_ceil(width), log2_ceil(height)
    ls = min(lw, lh)
    if ls > 4 + level:
        return None
    base = ls - 4 if ls > 4 else 0
    p = level - base
    if p < 3:
        return (0, 16 >> p) if lw > lh else (16 >> p, 0)
    if lw > lh:
        off = (1 << (lw - base)) >> (p - 2)
        x, y = off, 0
    else:
        off = (1 << (lh - base)) >> (p - 2)
        x, y = 0, off
    return x, y


def packed_base(width: int, height: int) -> int:
    """First level stored in the packed mip tail."""
    ls = min(log2_ceil(width), log2_ceil(height))
    return ls - 4 if ls > 4 else 0


def untile_level(data: bytes, base: int, f: Fetch, level: int, block: int, bpb: int,
                 ox: int = 0, oy: int = 0, pitch_blocks: int | None = None) -> bytes:
    w, h, bw, bh = level_dims(f, level, block)
    if pitch_blocks is None:
        pitch_blocks = ((bw + 31) & ~31)
    offs = offsets(bw, bh, pitch_blocks, bpb, ox, oy)
    return b"".join(data[base + o:base + o + bpb] for o in offs)


def level_size(bw: int, bh: int, bpb: int) -> int:
    """Bytes a tiled level occupies: both dimensions padded to 32 blocks, 4K aligned."""
    return (((bw + 31) & ~31) * ((bh + 31) & ~31) * bpb + 4095) & ~4095


def surface_layout(f: Fetch, block: int, bpb: int, levels: int, faces: int = 1):
    """-> {(face, level): (address, ox, oy, pitch_blocks)} of a tiled texture.

    Level 0 sits at the base address, the other levels at the mip address,
    each level padded to 32x32 blocks and 4K and holding all faces back to
    back.  With packed mips, the levels from packed_base() on share one tile
    (per face) placed where the first of them would be."""
    pb = packed_base(f.width, f.height) if f.packed else levels
    out = {}
    addr = f.base_addr
    tail = None
    for lv in range(levels):
        if lv == 1:
            addr = f.mip_addr if f.mip_addr or not f.packed or pb > 0 else addr
        w, h, bw, bh = level_dims(f, lv, block)
        if lv >= pb:
            if tail is None:
                tw, th, tbw, tbh = level_dims(f, pb, block)
                tail = (addr, (tbw + 31) & ~31, level_size(tbw, tbh, bpb))
                addr += tail[2] * faces
            ox, oy = packed_mip_offset(f.width, f.height, lv)
            for face in range(faces):
                out[face, lv] = (tail[0] + face * tail[2], ox // block, oy // block, tail[1])
        else:
            size = level_size(bw, bh, bpb)
            for face in range(faces):
                out[face, lv] = (addr + face * size, 0, 0, (bw + 31) & ~31)
            addr += size * faces
    return out


def to_linear(data: bytes, f: Fetch, levels: int, faces: int = 1, face_major: bool = True) -> bytes:
    """Untile and unswap a whole 360 texture into PC order: faces outermost
    (face_major) or levels outermost, each level row-major blocks."""
    block, bpb, _ = FORMATS[f.fmt]
    data = swap(data, f.endian)
    lay = surface_layout(f, block, bpb, levels, faces)
    need = max(a + level_size(p, p, bpb) for a, _, _, p in lay.values())
    if len(data) < need:
        data += bytes(need - len(data))  # the tail tile is stored truncated
    order = [(fc, lv) for fc in range(faces) for lv in range(levels)] if face_major else \
            [(fc, lv) for lv in range(levels) for fc in range(faces)]
    parts = []
    for fc, lv in order:
        a, ox, oy, pitch = lay[fc, lv]
        if f.tiled:
            parts.append(untile_level(data, a, f, lv, block, bpb, ox, oy, pitch))
        else:
            w, h, bw, bh = level_dims(f, lv, block)
            row = pitch * bpb
            parts.append(b"".join(data[a + (oy + y) * row + ox * bpb:a + (oy + y) * row + (ox + bw) * bpb]
                                  for y in range(bh)))
    return b"".join(parts)
