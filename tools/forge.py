"""Reader for Scimitar (Prince of Persia 2008) .forge archives.

Container layout (little-endian on both PC and Xbox 360):

  0x00  char[9]  "scimitar\\0"
  0x09  u32      version (0x1A)
  0x0D  u64      offset of file-data header
  ...
  file-data header:
        u32 file_count, u32 ?, u64 ?, i64 ?, u32 max_files, u32 ?, u64 first_block
  block header:
        u32 index_count, u32 ?, u64 index_table, i64 next_block,
        u32 index_start, u32 index_end, u64 name_table, u64 raw_table
  index entry (16 bytes):   u64 offset, u32 id, u32 size
  name entry (188 bytes):   u32 size, u64 hash, 16 bytes ?, u32 a, i32 b, u32 c,
                            u32 timestamp, char[128] name, u32[4] tail
"""
from __future__ import annotations

import struct
import sys
from dataclasses import dataclass, field

NAME_ENTRY = struct.Struct("<IQ16sIiII128s16s")
assert NAME_ENTRY.size == 188


@dataclass
class Entry:
    offset: int
    id: int
    size: int
    name: str = ""
    hash: int = 0
    unk16: bytes = b""
    a: int = 0
    b: int = 0
    c: int = 0
    timestamp: int = 0
    tail: bytes = b""


@dataclass
class Forge:
    path: str
    version: int = 0
    header_offset: int = 0
    header: tuple = ()
    blocks: list = field(default_factory=list)
    entries: list[Entry] = field(default_factory=list)

    @classmethod
    def open(cls, path: str) -> "Forge":
        f = cls(path)
        with open(path, "rb") as fh:
            magic = fh.read(9)
            if magic != b"scimitar\0":
                raise ValueError(f"{path}: not a forge ({magic!r})")
            f.version, f.header_offset = struct.unpack("<IQ", fh.read(12))
            fh.seek(f.header_offset)
            f.header = struct.unpack("<IIQqIIQ", fh.read(40))
            block = f.header[6]
            while block not in (-1, 0xFFFFFFFFFFFFFFFF):
                fh.seek(block)
                bh = struct.unpack("<IIQqIIQQ", fh.read(48))
                f.blocks.append((block, bh))
                count, _, idx_off, nxt, _, _, name_off, _ = bh
                fh.seek(idx_off)
                raw = fh.read(16 * count)
                ents = [Entry(*struct.unpack_from("<QII", raw, i * 16)) for i in range(count)]
                fh.seek(name_off)
                raw = fh.read(188 * count)
                for i, e in enumerate(ents):
                    size, h, u16, a, b, c, ts, name, tail = NAME_ENTRY.unpack_from(raw, i * 188)
                    e.name = name.split(b"\0", 1)[0].decode("latin-1")
                    e.hash, e.unk16, e.a, e.b, e.c, e.timestamp, e.tail = h, u16, a, b, c, ts, tail
                    if size != e.size:
                        print(f"warn: {e.name} size mismatch {size} != {e.size}", file=sys.stderr)
                f.entries.extend(ents)
                block = nxt
        return f

    def read(self, e: Entry) -> bytes:
        """Raw entry bytes. FILEDATA entries carry a 0x1B8-byte header that the
        recorded size does not include; it is added here."""
        with open(self.path, "rb") as fh:
            fh.seek(e.offset)
            head = fh.read(8)
            extra = 0x1B8 if head == b"FILEDATA" else 0
            return head + fh.read(e.size + extra - 8)

    def find(self, name: str) -> Entry:
        for e in self.entries:
            if e.name == name:
                return e
        raise KeyError(name)


def main(argv):
    import argparse

    ap = argparse.ArgumentParser()
    ap.add_argument("forge")
    ap.add_argument("-x", "--extract", help="extract all entries to this dir")
    args = ap.parse_args(argv)
    f = Forge.open(args.forge)
    print(f"version={f.version:#x} header={f.header} blocks={len(f.blocks)} files={len(f.entries)}")
    for e in f.entries:
        print(f"{e.id:08x} {e.offset:#012x} {e.size:>10} a={e.a} b={e.b} c={e.c} {e.name}")
    if args.extract:
        import os

        os.makedirs(args.extract, exist_ok=True)
        with open(f.path, "rb") as fh:
            for e in f.entries:
                fh.seek(e.offset)
                safe = "".join(ch if ch.isalnum() or ch in "._-" else "_" for ch in e.name)
                with open(os.path.join(args.extract, f"{e.id:08x}_{safe}"), "wb") as out:
                    out.write(fh.read(e.size))


if __name__ == "__main__":
    main(sys.argv[1:])
