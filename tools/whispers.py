"""The two Ballroom whispers that only the Xbox 360 disc has, in 5 languages: a zip of 10 small sound files, kept outside the repository.

Usage: python tools/whispers.py pack [--x360-dir assets/base]   from the files of the 360 main game (Data360_StreamedSounds*.forge)
       python tools/whispers.py fetch                           from URL below
Both write out/build/whispers.zip, which the converter uses and build_release.py packs. It is always the same file, byte for byte (SHA256).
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

URL = "https://github.com/laymonage/pop-unsealed/releases/download/build-files/whispers.zip"  # the pre-release "build-files", only there for this file
SHA256 = "d89cf61d2cca538248a1b814417dbdae31cc7e6e8bd8ab519783c852d2fe74bb"


def pack(x360_dir):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf, "w") as z:  # stored, with a fixed date: the same bytes everywhere
        for t in portdata.tables()["sounds"]["streams"]:
            fg = forge.Forge.open(os.path.join(x360_dir, t["forge"].replace("_dlc.forge", ".forge")))
            info = zipfile.ZipInfo(t["name"])
            info.create_system = 0
            z.writestr(info, next(fg.read(e) for e in fg.entries if e.name == t["name"]))
    return buf.getvalue()


def fetch():
    if not URL:
        sys.exit("whispers.zip has no download address yet (URL in tools/whispers.py)")
    with urllib.request.urlopen(URL, timeout=60) as r:
        return r.read()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("pack", "fetch"))
    ap.add_argument("--x360-dir", default=objindex.X360_DIR)
    a = ap.parse_args()
    data = pack(a.x360_dir) if a.command == "pack" else fetch()
    if (got := hashlib.sha256(data).hexdigest()) != SHA256:
        sys.exit(f"not the expected file: SHA-256 {got}, {len(data)} bytes")
    os.makedirs(os.path.dirname(portdata.WHISPERS), exist_ok=True)
    with open(portdata.WHISPERS, "wb") as fh:
        fh.write(data)
    print(f"{portdata.WHISPERS}: {len(data)} bytes")


if __name__ == "__main__":
    main()
