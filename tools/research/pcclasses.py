"""Ids of all named types (classes, enums and their values) in the PC exe: every {name pointer, ..., CRC32 of the name} in its data.

Usage: python tools/research/pcclasses.py [IMAGE.exe] [OUT.json]     (default: out/pcexe/pop_dump.exe from tools/research/pcdump.py, out/pcexe/pc_class_ids.json)
"""
import json, os, re, struct, sys, zlib
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BASE = 0x400000
NAME = re.compile(rb"[A-Za-z_][A-Za-z0-9_:<>, ]*\0")


def ids(d: bytes) -> set:
    out, n = set(), len(d) // 4
    w = struct.unpack("<%dI" % n, d[:4 * n])
    for i, p in enumerate(w[:-2]):
        if BASE <= p < BASE + len(d) and (m := NAME.match(d, p - BASE, p - BASE + 200)):
            c = zlib.crc32(m[0][:-1])
            if c in w[i + 1:i + 3]:
                out.add(c)
    return out


if __name__ == "__main__":
    a = sys.argv[1:] + [None, None]
    r = ids(open(a[0] or os.path.join(ROOT, "out", "pcexe", "pop_dump.exe"), "rb").read())
    json.dump(sorted(r), open(a[1] or os.path.join(ROOT, "out", "pcexe", "pc_class_ids.json"), "w"))
    print(len(r), "ids")
