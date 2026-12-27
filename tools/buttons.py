"""The PlayStation button icons (unsealed.ini [Controller] ButtonIcons=PlayStation): 10 small pictures of the PS3 version, kept outside the repository.

Usage: python tools/buttons.py pack FORGE     from USRDIR/dataps3.forge of the PS3 game (any program for PS3 packages extracts it)
       python tools/buttons.py fetch          from URL below
Both write out/build/buttons.zip and unpack it to out/build/unsealed/buttons, where build_release.py, setup.py and install_pc.py take the icons from.
The zip is always the same file, byte for byte (SHA256). Without it the mod has no icons to switch to; packs of players still work.
"""
import argparse
import hashlib
import io
import os
import struct
import sys
import urllib.request
import zipfile
import zlib

import datafile
import forge
import objindex

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
BUILD = os.path.join(ROOT, "out", "build")
ZIP, DIR = os.path.join(BUILD, "buttons.zip"), os.path.join(BUILD, "unsealed", "buttons")
URL = "https://github.com/laymonage/pop-unsealed/releases/download/build-files/buttons.zip"  # the pre-release "build-files", as whispers.zip
SHA256 = "8e0875c6281cf914e4e778a07bf20c20f58e1869da1795de90a4f58c50efc61a"
# file name (the Xbox button, see src/extras/buttons.cpp) -> texture PS3_<name>_Map
ICONS = {"a": "button_x", "b": "button_c", "x": "button_s", "y": "button_t", "lt": "left_trigger", "rt": "right_trigger", "ls": "left_thumbstick",
         "rs": "right_thumbstick", "start": "start", "back": "select"}
TEXTURE, COMPILED, DXT5 = 0xA2B7E917, struct.pack(">I", 0x13237FE9), 5


def dxt5(d, w, h):
    """-> RGBA rows, top to bottom"""
    def rgb(c):
        return (c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31

    out = [bytearray(4 * w) for _ in range(h)]
    for i in range(w * h // 16):
        a0, a1, alpha, c0, c1, bits = struct.unpack("<BB6sHHI", d[16 * i:16 * i + 16])
        alpha = int.from_bytes(alpha, "little")
        table = [a0, a1] + ([((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)] if a0 > a1 else [((5 - k) * a0 + k * a1) // 5 for k in range(1, 5)] + [0, 255])
        p, q = rgb(c0), rgb(c1)
        colours = [p, q, tuple((2 * x + y) // 3 for x, y in zip(p, q)), tuple((x + 2 * y) // 3 for x, y in zip(p, q))]
        for k in range(16):
            x, y = i % (w // 4) * 4 + k % 4, i // (w // 4) * 4 + k // 4
            out[y][4 * x:4 * x + 4] = bytes((*colours[bits >> 2 * k & 3], table[alpha >> 3 * k & 7]))
    return out[::-1]  # the game's textures are upside down


def png(rows, w):
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    raw = b"".join(b"\0" + bytes(r) for r in rows)
    # stored, not compressed: the same bytes with every zlib
    blocks = b"".join(struct.pack("<BHH", i + 65535 >= len(raw), len(raw[i:i + 65535]), 65535 - len(raw[i:i + 65535])) + raw[i:i + 65535]
                      for i in range(0, len(raw), 65535))
    data = b"\x78\x01" + blocks + struct.pack(">I", zlib.adler32(raw))
    return b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, len(rows), 8, 6, 0, 0, 0)) + chunk(b"IDAT", data) + chunk(b"IEND", b"")


def pack(path):
    fg = forge.Forge.open(path)
    df = datafile.DataFile.parse(fg.read(fg.find("Game Bootstrap")))
    maps = {}
    for _, obj in df.objects:
        cid, name, _, start = objindex.envelope(obj, ">")
        if cid == TEXTURE:
            maps[name] = obj[start:]
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:  # stored, with a fixed date
        for f, name in ICONS.items():
            body = maps[f"PS3_{name}_Map"]
            w, h, _, fmt = struct.unpack_from(">4I", body, 8)
            if fmt != DXT5:
                sys.exit(f"PS3_{name}_Map has format {fmt}, expected {DXT5}")
            at = body.index(COMPILED) + 8 + 128  # length, header of the PS3 texture
            info = zipfile.ZipInfo(f"PlayStation/{f}.png")
            info.create_system = 0
            z.writestr(info, png(dxt5(body[at:at + w * h], w, h), w))
    return buf.getvalue()


def fetch():
    with urllib.request.urlopen(URL, timeout=60) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("pack", "fetch"))
    ap.add_argument("forge", nargs="?")
    a = ap.parse_args()
    if a.command == "pack" and not a.forge:
        ap.error("pack needs dataps3.forge")
    data = pack(a.forge) if a.command == "pack" else fetch()
    if (got := hashlib.sha256(data).hexdigest()) != SHA256:
        sys.exit(f"not the expected file: SHA-256 {got}, {len(data)} bytes")
    os.makedirs(BUILD, exist_ok=True)
    with open(ZIP, "wb") as fh:
        fh.write(data)
    with zipfile.ZipFile(ZIP) as z:
        z.extractall(DIR)
    print(f"{ZIP}: {len(data)} bytes, unpacked to {DIR}")


if __name__ == "__main__":
    main()
