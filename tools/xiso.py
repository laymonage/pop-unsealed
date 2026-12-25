"""Read files from an Xbox 360 disc image (.iso with the XDVDFS file system).

Usage: python tools/xiso.py IMAGE                    list the files
       python tools/xiso.py IMAGE OUT_DIR NAME...    extract the files with these names
Import: d = Disc(path); d.files -> {path: (offset, size)}; d.extract(path, out_path)
"""
import os
import struct
import sys

SECTOR = 0x800
MAGIC = b"MICROSOFT*XBOX*MEDIA"
STARTS = (0, 0xFD90000, 0x2080000, 0x18300000)  # where the game partition begins, by kind of image


class DiscError(Exception):
    pass


class Disc:
    def __init__(self, path):
        self.f = open(path, "rb")
        self.size = os.path.getsize(path)
        for self.base in STARTS:
            head = self._read(32, 28)
            if head[:20] == MAGIC:
                break
        else:
            raise DiscError("not an Xbox 360 disc image")
        self.files = {}
        self._dir("", *struct.unpack_from("<II", head, 20), 0)

    def _read(self, sector, size):
        self.f.seek(self.base + sector * SECTOR)
        return self.f.read(size)

    def _dir(self, prefix, sector, size, depth):
        if depth > 16 or size > 1 << 24:
            raise DiscError("the disc image is damaged (folders)")
        table = self._read(sector, size)
        if len(table) != size:
            raise DiscError("the disc image is cut off")
        todo, seen = [0] if size else [], set()
        while todo:
            o = todo.pop()
            if o in seen or o + 14 > size:
                raise DiscError("the disc image is damaged (folder entry)")
            seen.add(o)
            left, right, start, length, attr, n = struct.unpack_from("<HHIIBB", table, o)
            if left == 0xFFFF:  # padding of an empty folder
                continue
            name = table[o + 14:o + 14 + n].decode("latin-1")
            if not name or name in (".", "..") or any(c in name for c in '/\\:\0'):
                raise DiscError("the disc image is damaged (file name)")
            todo += [4 * x for x in (left, right) if x]
            if attr & 0x10:
                self._dir(prefix + name + "/", start, length, depth + 1)
            else:
                self.files[prefix + name] = self.base + start * SECTOR, length

    def extract(self, path, out):
        """Write a file; an incomplete one never keeps the final name."""
        offset, left = self.files[path]
        if offset + left > self.size:
            raise DiscError("the disc image is cut off")
        self.f.seek(offset)
        tmp = out + ".part"
        try:
            with open(tmp, "wb") as o:
                while left:
                    d = self.f.read(min(left, 1 << 22))
                    if not d:
                        raise DiscError("the disc image is cut off")
                    o.write(d)
                    left -= len(d)
            os.replace(tmp, out)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)


def main():
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    try:
        d = Disc(sys.argv[1])
        for path, (_, size) in sorted(d.files.items()):
            if len(sys.argv) == 2:
                print("%12d  %s" % (size, path))
            elif os.path.basename(path) in sys.argv[3:]:
                os.makedirs(sys.argv[2], exist_ok=True)
                d.extract(path, os.path.join(sys.argv[2], os.path.basename(path)))
                print("extracted", path)
    except DiscError as e:
        sys.exit("%s: %s" % (sys.argv[1], e))


if __name__ == "__main__":
    main()
