"""Lists the attack records (class f5faa4c3) of the duel packs with their timing values.

Usage: python tools/research/duel_attacks.py dlc | main     (the Epilogue's 360 files in assets/epilogue, or the PC main game)
"""
import concurrent.futures as cf, glob, os, struct, sys
from collections import Counter
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile, forge, games, objindex


def job(a):
    path, i = a; fg = forge.Forge.open(path); out = {}
    for e in fg.entries[i::8]:
        try: df = datafile.DataFile.parse(fg.read(e))
        except Exception: continue
        pat = struct.pack(df.endian + "I", 0xF5FAA4C3)
        for oid, b in df.objects:
            j = -1
            while (j := b.find(pat, j + 1)) >= 0:
                if len(b) >= j + 43:
                    out.setdefault((oid, objindex.envelope(b, df.endian)[1]), []).append(
                        struct.unpack_from(df.endian + "I", b, j - 4) + struct.unpack_from(df.endian + "IIIffII", b, j + 15))
    return out


if __name__ == "__main__":
    dlc = sys.argv[1] == "dlc"
    files = glob.glob(os.path.join(objindex.DLC_DIR, "Data360_DLCWorld.forge") if dlc else os.path.join(games.ANY, "DataPC*.forge"))
    files = [f for f in files if dlc or not (objindex.is_ours(f) or any(x in f for x in ("Sounds", "lod", "_Ext")))]
    packs = {}
    with cf.ProcessPoolExecutor(8) as ex:
        for r in ex.map(job, [(f, i) for f in files for i in range(8)]): packs.update(r)
    for (oid, name), rows in sorted(packs.items()):
        for r in rows: print("%08x %-32s attack %08x  %08x n%d %d  +24=%.2f speed=%.2f  %x %d" % (oid, name, *r))
    print(len(packs), "packs;", "(+24, speed):", Counter((round(r[4], 3), round(r[5], 3)) for v in packs.values() for r in v).most_common(8))
