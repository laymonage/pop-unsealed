"""Dump the English subtitles of the main game and the Epilogue as TSV files (UTF-8).

A subtitle is a string of the LocalizationPackage that a dialogue sound points to (ExtraOasisInfo table); the package's other strings go to a
separate file. Layouts: ParsePackage / ParseOasis in src/ui/loc.cpp.
Usage: python tools/research/dump_subtitles.py [GAME DIR]    (reads out/pc for the Epilogue; writes out/subtitles/{main,epilogue}_{subtitles,other}.tsv)
"""
import os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile, forge
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import games  # noqa: E402
GAME = sys.argv[1] if len(sys.argv) > 1 else games.ANY
PC, OUT = os.path.join(ROOT, "out", "pc"), os.path.join(ROOT, "out", "subtitles")
STRING, OASIS = struct.pack("<I", 0x5fc9ce4d), struct.pack("<I", 0x50ed52f8)
PACKAGE = "LocalizationPackage_English"


def obj(path, entry, oid):
    fg = forge.Forge.open(path)
    return dict(datafile.DataFile.parse(fg.read(next(e for e in fg.entries if e.name == entry))).objects)[oid]

def strings(b):
    p = b.index(STRING); count = struct.unpack_from("<I", b, p - 9)[0]; out = []
    while b[p:p + 4] == STRING:
        i, n = struct.unpack_from("<2I", b, p + 4)
        out.append((i, b[p + 12:p + 12 + 2 * n].decode("utf-16-le"))); p += 19 + 2 * n
    assert len(out) == count, (len(out), count)
    return out

def oasis(b):
    p = b.index(OASIS); count = struct.unpack_from("<I", b, p - 9)[0]; out = {}; n = 0
    while b[p:p + 4] == OASIS:
        s, snd = struct.unpack_from("<2I", b, p + 4); out.setdefault(s, []).append(snd); p += 22; n += 1
    assert n == count, (n, count)
    return out

def write(name, head, rows):
    with open(os.path.join(OUT, name), "w", encoding="utf-8", newline="\n") as f:
        f.write("\t".join(head) + "\n")
        for r in rows: f.write("\t".join(r) + "\n")
    print("%6d  %s" % (len(rows), os.path.join(OUT, name)))


os.makedirs(OUT, exist_ok=True)
for tag, pkg, tab in (("main", (os.path.join(GAME, "DataPC_lod.forge"), PACKAGE, 0x73e08008), (os.path.join(GAME, "DataPC.forge"), "Game Bootstrap", 0xbd3)),
                      ("epilogue", (os.path.join(PC, "DataPC_lod_dlc.forge"), PACKAGE, 0x187ac005), (os.path.join(PC, "DataPC_DLCWorld.forge"), "DLCWorld", 0xe5298007))):
    st, snd = sorted(strings(obj(*pkg))), oasis(obj(*tab))
    esc = lambda t: t.replace("\r", "").replace("\n", "\\n").replace("\t", "\\t")
    write(tag + "_subtitles.tsv", ("string_id", "sound_ids", "text"), [(str(i), ",".join("%08x" % s for s in snd[i]), esc(t)) for i, t in st if i in snd])
    write(tag + "_other.tsv", ("string_id", "text"), [(str(i), esc(t)) for i, t in st if i not in snd])
    print("        dialogue entries without a string: %d" % len(set(snd) - {i for i, _ in st}))
