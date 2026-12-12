"""Scimitar FILEDATA container (one forge entry) <-> list of serialized objects.

Layout of a forge entry:
  0x000  "FILEDATA" + name (zero padded)       ... header is 0x1B8 bytes
  0x187  u32 id, u32 size, u64 hash, ...         (little-endian on all platforms)
  0x1B8  compressed block #1: u16 count, {u32 id, u32 size}[count]
         compressed block #2: concatenated object payloads
Compressed blocks use platform endianness (PC little, X360 big):
  u64 magic 0x1004FA9957FBAA33, u16 version(1), u8 type(2=LZO2A),
  u16 max_chunk, u16 max_chunk, u16 nchunks, {u16 usize, u16 csize}[n],
  then per chunk: u32 checksum, csize bytes.
"""
from __future__ import annotations

import struct
import sys
from dataclasses import dataclass

import lzo2a

MAGIC = 0x1004FA9957FBAA33
HEADER_SIZE = 0x1B8


def read_block(buf: bytes, pos: int, e: str):
    magic, ver, typ, mc1, mc2, n = struct.unpack_from(e + "QHBHHH", buf, pos)
    if magic != MAGIC:
        raise ValueError(f"bad block magic {magic:#x} at {pos:#x}")
    pos += 17
    chunks = [struct.unpack_from(e + "HH", buf, pos + 4 * i) for i in range(n)]
    pos += 4 * n
    out = bytearray()
    for us, cs in chunks:
        us = us or 0x10000
        cs = cs or 0x10000
        pos += 4  # checksum
        data = buf[pos:pos + cs]
        pos += cs
        if cs == us:
            out += data
        else:
            out += lzo2a.decompress(data, us)
    return bytes(out), pos, (ver, typ, mc1, mc2)


@dataclass
class DataFile:
    header: bytes
    endian: str
    objects: list  # list of (id, bytes)
    block_info: tuple = ()

    @classmethod
    def parse(cls, buf: bytes) -> "DataFile":
        if buf[:8] != b"FILEDATA":
            raise ValueError("not a FILEDATA entry")
        header = buf[:HEADER_SIZE]
        magic_le = struct.unpack_from("<Q", buf, HEADER_SIZE)[0]
        e = "<" if magic_le == MAGIC else ">"
        table, pos, info = read_block(buf, HEADER_SIZE, e)
        data, pos, _ = read_block(buf, pos, e)
        n = struct.unpack_from(e + "H", table, 0)[0]
        objs = []
        off = 0
        for i in range(n):
            oid, size = struct.unpack_from(e + "II", table, 2 + 8 * i)
            objs.append((oid, data[off:off + size]))
            off += size
        if off != len(data):
            print(f"warn: table covers {off} of {len(data)} bytes", file=sys.stderr)
        return cls(header, e, objs, info)

    @property
    def name(self):
        return self.header[8:0x187].split(b"\0", 1)[0].decode("latin-1")


if __name__ == "__main__":
    import forge

    fg = forge.Forge.open(sys.argv[1])
    want = sys.argv[2] if len(sys.argv) > 2 else None
    for ent in fg.entries:
        if want and ent.name != want:
            continue
        raw = fg.read(ent)
        if raw[:8] != b"FILEDATA":
            print(f"{ent.name}: not FILEDATA ({raw[:8]!r})")
            continue
        try:
            df = DataFile.parse(raw)
        except Exception as ex:
            print(f"{ent.name}: ERROR {ex}")
            continue
        total = sum(len(o) for _, o in df.objects)
        print(f"{ent.name}: {len(df.objects)} objects, {total} bytes, endian {df.endian}")
