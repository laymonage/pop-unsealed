"""Sounds that the Epilogue plays, but that neither its files nor the PC game have: a zip of 13 small sound files, kept outside the repository.
  10  two whispers of the Ballroom in 5 languages, from the Xbox 360's main game (the PS3's DLC lacks them too)
  3   variants of a sound of the Hunter who loses a clash, from the PS3's main game. Only for the PS3's DLC, the Xbox 360's has them.

Usage: python tools/sfx_gaps.py pack [--x360-dir assets/base] --ps3-dir DIR   from the files of the main games (*_StreamedSounds*.forge)
       python tools/sfx_gaps.py fetch                                         from URL below
Both write out/build/sfx-gaps.zip, which the converter uses and build_release.py packs. It is always the same file, byte for byte (SHA256).
Without it the converter writes silence.
"""
import argparse
import hashlib
import io
import os
import sys
import urllib.request
import zipfile

import forge
import objindex
import portdata

URL = "https://github.com/laymonage/pop-unsealed/releases/download/build-files/sfx-gaps.zip"  # the pre-release "build-files"
SHA256 = "6a16bb79a2850f05960792a24b01e8abff036dc08144fe2564b8799f53b0015b"


def pack(x360_dir, ps3_dir):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:  # stored, with a fixed date: the same bytes everywhere
        sounds = portdata.tables()["sounds"]
        for folder, t in [(x360_dir, t) for t in sounds["streams"]] + [(ps3_dir, t) for t in sounds["ps3_streams"]]:
            name = t["forge"].replace("_dlc.forge", ".forge")
            fg = forge.Forge.open(os.path.join(folder, name if folder == x360_dir else name.lower().replace("data360", "dataps3")))
            info = zipfile.ZipInfo(t["name"])
            info.create_system = 0
            z.writestr(info, next(fg.read(e) for e in fg.entries if e.name == t["name"]))
    return buf.getvalue()


def fetch():
    if not URL:
        sys.exit("sfx-gaps.zip has no download address yet (URL in tools/sfx_gaps.py)")
    with urllib.request.urlopen(URL, timeout=60) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("pack", "fetch"))
    ap.add_argument("--x360-dir", default=objindex.X360_DIR)
    ap.add_argument("--ps3-dir", help="folder with dataps3_streamedsounds.forge (USRDIR of the PS3's main game)")
    a = ap.parse_args()
    if a.command == "pack" and not a.ps3_dir:
        ap.error("pack needs --ps3-dir")
    data = pack(a.x360_dir, a.ps3_dir) if a.command == "pack" else fetch()
    if (got := hashlib.sha256(data).hexdigest()) != SHA256:
        sys.exit(f"not the expected file: SHA-256 {got}, {len(data)} bytes")
    os.makedirs(os.path.dirname(portdata.SFX_GAPS), exist_ok=True)
    with open(portdata.SFX_GAPS, "wb") as fh:
        fh.write(data)
    print(f"{portdata.SFX_GAPS}: {len(data)} bytes")


if __name__ == "__main__":
    main()
