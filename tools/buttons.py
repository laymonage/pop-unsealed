"""The button icons (unsealed.ini [Controller] ButtonIcons=PlayStation or Xbox): small pictures of the console versions, kept outside the repository.

Usage: python tools/buttons.py pack PS3FORGE XBOXFORGE     from USRDIR/dataps3.forge of the PS3 game (any program for PS3 packages extracts it) and
                                                           Data360.forge of the Xbox 360 game's disc
       python tools/buttons.py fetch                       from URL below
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
import x360tex

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
BUILD = os.path.join(ROOT, "out", "build")
ZIP, DIR = os.path.join(BUILD, "buttons.zip"), os.path.join(BUILD, "unsealed", "buttons")
URL = "https://github.com/laymonage/pop-unsealed/releases/download/build-files/buttons.zip"  # the pre-release "build-files", as sfx-gaps.zip
SHA256 = "b8cbdb996fc8c992fac8cff3e3dc1bdfb119d2db61198153e352385d73474828"
COMMON = {"lt": "left_trigger", "rt": "right_trigger", "ls": "left_thumbstick", "rs": "right_thumbstick", "start": "start", "back": "select",
          "lb": "left_button", "rb": "right_button"}
# pack -> file name (the Xbox button, see src/input/buttons.cpp) -> texture. lb and rb are used only with ButtonPrompts, otherwise they are there to be copied into other packs.
ICONS = {"PlayStation": {f: f"PS3_{n}_Map" for f, n in ({"a": "button_x", "b": "button_c", "x": "button_s", "y": "button_t"} | COMMON).items()},
         "Xbox": {f: f"Xbox_{n}_Map" for f, n in ({"a": "button_a", "b": "button_b", "x": "button_x", "y": "button_y"} | COMMON).items()}}
# the picture of the whole controller (ControllerView), 512 x 256; the file name says where its labels are (src/input/controllerview.cpp)
CONTROLLER = {"PlayStation": ("controller_ps", "PS3_controller_Map"), "Xbox": ("controller", "XboxController_Map")}
TEXTURE, COMPILED, DXT3, DXT5 = 0xA2B7E917, struct.pack(">I", 0x13237FE9), 4, 5


def decode(d, w, h, fmt):
    """-> RGBA rows, top to bottom"""
    def rgb(c):
        return (c >> 11) * 255 // 31, (c >> 5 & 63) * 255 // 63, (c & 31) * 255 // 31

    out = [bytearray(4 * w) for _ in range(h)]
    for i in range(w * h // 16):
        a0, a1, alpha, c0, c1, bits = struct.unpack("<BB6sHHI", d[16 * i:16 * i + 16])
        if fmt == DXT3:
            alphas = [(int.from_bytes(d[16 * i:16 * i + 8], "little") >> 4 * k & 15) * 17 for k in range(16)]
        alpha = int.from_bytes(alpha, "little")
        table = [a0, a1] + ([((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)] if a0 > a1 else [((5 - k) * a0 + k * a1) // 5 for k in range(1, 5)] + [0, 255])
        p, q = rgb(c0), rgb(c1)
        colours = [p, q, tuple((2 * x + y) // 3 for x, y in zip(p, q)), tuple((x + 2 * y) // 3 for x, y in zip(p, q))]
        for k in range(16):
            x, y = i % (w // 4) * 4 + k % 4, i // (w // 4) * 4 + k // 4
            out[y][4 * x:4 * x + 4] = bytes((*colours[bits >> 2 * k & 3], alphas[k] if fmt == DXT3 else table[alpha >> 3 * k & 7]))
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


def blocks_ps3(blob, size):
    return blob[80:80 + size]  # after the header


def blocks_xbox(blob, size):
    fetch = x360tex.Fetch.parse(struct.unpack_from(">6I", blob, 32))
    return x360tex.to_linear(blob[84:], fetch, 1)[:size]


def textures(path):
    """-> {name: body} of the textures that are always loaded"""
    fg = forge.Forge.open(path)
    df = datafile.DataFile.parse(fg.read(fg.find("Game Bootstrap")))
    maps = {}
    for _, obj in df.objects:
        cid, name, _, start = objindex.envelope(obj, ">")
        if cid == TEXTURE:
            maps[name] = obj[start:]
    return maps


def pack(ps3, xbox):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:  # stored, with a fixed date
        for folder, path, blocks in (("PlayStation", ps3, blocks_ps3), ("Xbox", xbox, blocks_xbox)):
            maps = textures(path)
            for f, name in (ICONS[folder] | dict([CONTROLLER[folder]])).items():
                body = maps[name]
                w, h, _, fmt = struct.unpack_from(">4I", body, 8)
                if fmt != (expected := DXT3 if f.startswith("controller") else DXT5):
                    sys.exit(f"{name} has format {fmt}, expected {expected}")
                at = body.index(COMPILED) + 8  # after the length
                info = zipfile.ZipInfo(f"{folder}/{f}.png")
                info.create_system = 0
                z.writestr(info, png(decode(blocks(body[at:], w * h), w, h, fmt), w))
    return buf.getvalue()


def fetch():
    with urllib.request.urlopen(URL, timeout=60) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("pack", "fetch"))
    ap.add_argument("ps3forge", nargs="?")
    ap.add_argument("xboxforge", nargs="?")
    a = ap.parse_args()
    if a.command == "pack" and not a.xboxforge:
        ap.error("pack needs dataps3.forge and Data360.forge")
    data = pack(a.ps3forge, a.xboxforge) if a.command == "pack" else fetch()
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
