"""Read Xbox 360 STFS packages (CON, LIVE, PIRS), the format of downloaded content and title updates.

Usage: python tools/stfs.py PACKAGE                  list the files
       python tools/stfs.py PACKAGE OUT_DIR          extract them
Import: p = Package(path); p.name, p.title_id, p.content_type; p.files -> {path: Entry}; p.read(entry) yields blocks

Every block that is read is checked against the SHA-1 in the package's hash tables, so a damaged download is noticed.
The signature of the header is not checked.
"""
import hashlib
import os
import struct
import sys
from dataclasses import dataclass

BLOCK = 0x1000
LEVEL = (0xAA, 0xAA * 0xAA)  # data blocks below one hash table of level 0 and 1
END = 0xFFFFFF


class PackageError(Exception):
    pass


@dataclass
class Entry:
    path: str
    size: int
    start: int
    blocks: int
    is_dir: bool


class Package:
    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.f.read(0x971A)
        if h[:4] not in (b"CON ", b"LIVE", b"PIRS") or len(h) < 0x971A:
            raise PackageError("not an Xbox 360 package")
        header_size, self.content_type = struct.unpack_from(">II", h, 0x340)
        self.title_id = struct.unpack_from(">I", h, 0x360)[0]
        if struct.unpack_from(">I", h, 0x3A9)[0] != 0:
            raise PackageError("not an STFS package")
        self.name = h[0x411:0x411 + 0x80].decode("utf-16-be").split("\0")[0]
        self.base = (header_size + BLOCK - 1) & ~(BLOCK - 1)
        # volume descriptor: size, version, flags, table block count (u16 LE), table block (u24 LE), top hash, allocated, free blocks
        self.read_only = bool(h[0x37B] & 1)  # one copy of each hash table, otherwise two
        self.second_root = h[0x37B] >> 1 & 1
        table_blocks = struct.unpack_from("<H", h, 0x37C)[0]
        table_start = int.from_bytes(h[0x37E:0x381], "little")
        self.top_hash = h[0x381:0x395]
        self.total = struct.unpack_from(">I", h, 0x395)[0]
        self.top = 0 if self.total <= LEVEL[0] else 1 if self.total <= LEVEL[1] else 2
        self.tables = {}
        self.files = self._entries(b"".join(self._chain(table_start, table_blocks)))

    def _raw(self, block):
        self.f.seek(self.base + block * BLOCK)
        d = self.f.read(BLOCK)
        if len(d) != BLOCK:
            raise PackageError("the package is cut off")
        return d

    def _data_position(self, n):
        """Position of data block n, counted in blocks from the end of the header, past the hash tables in between."""
        copies = 1 if self.read_only else 2
        pos = n + (n // LEVEL[0] + 1) * copies
        if self.total > LEVEL[0]:
            pos += (n // LEVEL[1] + (1 if n >= LEVEL[0] else 0)) * copies if n < LEVEL[1] else (n // LEVEL[1] + 1) * copies
        if n >= LEVEL[1]:
            pos += copies
        return pos

    def _table_position(self, n, level):
        """Position of the hash table of this level that covers data block n (its first copy)."""
        copies = 1 if self.read_only else 2
        if level == 0:
            return self._data_position(n - n % LEVEL[0]) - copies
        if level == 1:  # the first one follows the first 0xAA data blocks, the others stand before their group
            return self._data_position(n - n % LEVEL[1] or LEVEL[0]) - 2 * copies
        return self._data_position(LEVEL[1]) - 3 * copies

    def _table(self, n, level):
        first = n - n % (LEVEL[level] if level < 2 else 1 << 24)
        key = level, first
        if key not in self.tables:
            if level == self.top:
                want, copy = self.top_hash, self.second_root
            else:
                e = self._hash_entry(n, level + 1)
                want, copy = e[:20], e[20] >> 6 & 1
            d = self._raw(self._table_position(n, level) + (0 if self.read_only else copy))
            if hashlib.sha1(d).digest() != want:
                raise PackageError("the package is damaged (hash table %d of block %d)" % (level, n))
            self.tables[key] = d
        return self.tables[key]

    def _hash_entry(self, n, level):
        i = (n if level == 0 else n // LEVEL[level - 1]) % 0xAA
        return self._table(n, level)[i * 24:i * 24 + 24]

    def _chain(self, n, count):
        for _ in range(count):
            if n == END or n >= self.total:
                raise PackageError("the package is damaged (block chain)")
            e = self._hash_entry(n, 0)
            d = self._raw(self._data_position(n))
            if hashlib.sha1(d).digest() != e[:20]:
                raise PackageError("the package is damaged (block %d)" % n)
            yield d
            n = int.from_bytes(e[21:24], "big")

    @staticmethod
    def _entries(table):
        out, dirs = {}, {0xFFFF: ""}
        for i in range(len(table) // 64):
            r = table[i * 64:i * 64 + 64]
            length = r[0x28] & 0x3F
            if not length:
                continue
            name = r[:length].decode("latin-1")
            parent, size = struct.unpack_from(">HI", r, 0x32)
            if parent not in dirs or name in (".", "..") or any(c in name for c in '/\\:\0'):
                raise PackageError("the package is damaged (file name)")
            path = dirs[parent] + name
            is_dir = bool(r[0x28] & 0x80)
            if is_dir:
                dirs[i] = path + "/"
            out[path] = Entry(path, size, int.from_bytes(r[0x2F:0x32], "little"), (size + BLOCK - 1) // BLOCK, is_dir)
        return out

    def read(self, entry):
        left = entry.size
        for d in self._chain(entry.start, entry.blocks):
            yield d[:left]
            left -= len(d)

    def extract(self, entry, path):
        """Write a file; an incomplete one never keeps the final name."""
        tmp = path + ".part"
        try:
            with open(tmp, "wb") as o:
                for d in self.read(entry):
                    o.write(d)
            os.replace(tmp, path)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    try:
        p = Package(sys.argv[1])
        print("%s, title %08X, content type %08X" % (p.name, p.title_id, p.content_type))
        for e in p.files.values():
            print("%12s  %s" % ("" if e.is_dir else e.size, e.path))
            if len(sys.argv) == 3:
                path = os.path.join(sys.argv[2], *e.path.split("/"))
                os.makedirs(path if e.is_dir else os.path.dirname(path), exist_ok=True)
                if not e.is_dir:
                    p.extract(e, path)
    except PackageError as e:
        sys.exit("%s: %s" % (sys.argv[1], e))


if __name__ == "__main__":
    main()
