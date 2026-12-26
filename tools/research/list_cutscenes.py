"""List the cutscenes in the PC game's data, as a map for testing the cutscene skip (notes/cutscene_skip_main_game.md).

An object counts if it holds a Scene (18b8c0de) with a PlayerActor and an ActingClip: those are the ones the skip reacts to. The classes are
found by their id in the object's bytes, so the clip counts are good, but whether the scene has its cutscene flag (+0x7a) is only known in the
game (loader log: "cutscene <id>: state 2 -> 3").
Columns: entity id (for UNSEALED_TEST_SCENE), name, forge, entry (area), clips, V = SoundPlayClips, S = AUTOSAV written, M = checkpoint in memory,
D = duel arena event, C = credits, and other class names with Video/Movie/Bink in them.
Usage: python tools/research/list_cutscenes.py [GAME DIR] > notes/main_game_cutscenes.txt      (about 10 s)
"""
import collections, glob, json, os, re, struct, sys, zlib
from multiprocessing import Pool
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile, forge
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import games  # noqa: E402
GAME = sys.argv[1] if len(sys.argv) > 1 else games.ANY
le = lambda v: struct.pack("<I", v)
SCENE, PLAYER, ACTING, SOUND, SAVE, CREDITS = 0x18b8c0de, 0xfc17d602, 0xf4928ee7, 0xa22a1bcd, 0x89febc19, 0x1883c49f
DUEL = zlib.crc32(b"DuelArenaEvent")
NAMES = {int(v["id"], 16): k for k, v in json.load(open(os.path.join(ROOT, "out", "x360", "classes_tu.json"))).items()}
VIDEO = {c: n for c, n in NAMES.items() if re.search("Video|Movie|Bink", n)}


def job(a):
    path, i, n = a
    fg = forge.Forge.open(path); out = []
    for e in fg.entries[i::n]:
        try:
            raw = fg.read(e)
            if raw[:8] != b"FILEDATA": continue
            objs = datafile.DataFile.parse(raw).objects
        except Exception: continue
        for oid, b in objs:
            if le(SCENE) not in b or le(PLAYER) not in b or le(ACTING) not in b: continue
            nl = struct.unpack_from("<I", b, 8)[0]
            kinds = [struct.unpack_from("<I", b, m.start() + 12)[0] for m in re.finditer(re.escape(le(SAVE)), b) if m.start() + 16 <= len(b)]
            flags = ["V%d" % b.count(le(SOUND)), *(["S"] if 1 in kinds else []), *(["M"] if 0 in kinds else []),
                     *(["D"] if le(DUEL) in b else []), *(["C"] if le(CREDITS) in b else []), *(n for c, n in VIDEO.items() if le(c) in b)]
            out.append((os.path.basename(path)[7:-6], e.name, b[12:12 + nl].decode("latin1"), oid, b.count(le(ACTING)), " ".join(flags)))
    return out


if __name__ == "__main__":
    jobs = [(p, i, 8) for p in sorted(glob.glob(os.path.join(GAME, "DataPC*.forge"))) if not re.search("Sounds|lod|DLC|_dlc|_Ext", p) for i in range(8)]
    seen = {}
    with Pool(8) as q:
        for rows in q.imap_unordered(job, jobs):
            for r in rows: seen.setdefault(r[3], r)
    for r in sorted(seen.values()): print("%08x  %-52s %-10s %-34s %2d  %s" % (r[3], r[2], r[0], r[1], r[4], r[5]))
    print("%d objects" % len(seen), file=sys.stderr)
