"""List the cutscenes in the PC game's data, as a map for testing the cutscene skip (notes/cutscene_skip_main_game.md).

An object counts if its Scene (18b8c0de) has the cutscene flag (+0x7a), the scenes the skip reacts to.
Columns: entity id (for UNSEALED_TEST_SCENE), name, forge, entry (area), flags, then what each checkpoint of the scene starts, in order.
Flags: V = SoundPlayClips, S = AUTOSAV written, M = checkpoint in memory, C = credits, A = AllowSkip (+0x7c, the engine's own unused skip).
Checkpoints: P, E, N, o = ActingClip of the Prince, Elika, an NPC, another actor; c = CameraClip; V = video; D = DuelArenaEvent (a fight begins or
ends); C = credits; - = none of these. The skip speeds up P, V, and E/N/o together with c. `!` before the name: has such a shot without the Prince.
Usage: python tools/research/list_cutscenes.py [GAME DIR | FORGE] > notes/main_game_cutscenes.txt      (about 10 s)
"""
import glob, json, os, re, struct, sys, zlib
from multiprocessing import Pool
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile, forge
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import games  # noqa: E402
GAME = sys.argv[1] if len(sys.argv) > 1 else games.ANY
le = lambda v: struct.pack("<I", v)
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]
SCENE, SOUND, SAVE, CREDITS, CHECKPOINT = 0x18b8c0de, 0xa22a1bcd, 0x89febc19, 0x1883c49f, 0x405df46e
DUEL = zlib.crc32(b"DuelArenaEvent")
NAMES = {int(v["id"], 16): k for k, v in json.load(open(os.path.join(ROOT, "out", "x360", "classes_tu.json"))).items()}
ACTORS = {c: n for c, n in NAMES.items() if n.endswith("Actor")}
CLIPS = {c: n for c, n in NAMES.items() if n.endswith("Clip")}
WHO = {"PlayerActor": "P", "LoverActor": "E", "NPCActor": "N"}
WHAT = {"CameraClip": "c", "VideoClip": "V", "PopCreditsClip": "C"}


def scene_tail(b):
    """Flags (+0x78, 79, 7a, 7c, 7d, 7e) and the clips each checkpoint starts; None if the bytes do not fit. The checkpoints come nested: all
    headers first, then from the last to the first two lists of references each: clips that end there, clips that start there."""
    o = [m.start() for m in re.finditer(re.escape(le(CHECKPOINT)), b)]
    if not o or b.count(le(SCENE)) != 1: return None
    n = len(o)
    if b[o[0] - 8:o[0] - 4] == b"\1\0\3\0" and b[o[0] - 12:o[0] - 8] != le(CHECKPOINT): n += 1  # converted files: the first one's class is unswapped
    p = o[-1] + 6
    try:
        for _ in range(2): p += {2: 5, 3: 1}[b[p]]  # previous and next checkpoint; 3 = none
        lists = []
        for _ in range(2 * n):
            c = u32(b, p); p += 4
            if c > 0x3fff or any(b[p + 5 * i] != 2 for i in range(c)): return None
            lists.append([u32(b, p + 5 * i + 1) for i in range(c)]); p += 5 * c
    except (KeyError, IndexError, struct.error): return None
    flags = b[p:p + 6]
    return None if len(flags) < 6 or max(flags) > 1 else (flags, lists[1::2][::-1])


def symbols(b, checkpoints):
    clips, order, actor = {}, [], None  # an actor's clips follow it
    for i in range(len(b) - 8):
        oid, c = struct.unpack_from("<II", b, i)
        if oid <= 0xffff: continue
        if c in ACTORS: actor = ACTORS[c]
        elif c in CLIPS and oid not in clips: clips[oid] = (actor, CLIPS[c]); order.append((i, oid))
    duel = {max((x for x in order if x[0] < m.start()), default=(0, 0))[1] for m in re.finditer(re.escape(le(DUEL)), b)}
    for cp in checkpoints:
        s = {"D"} if duel & set(cp) else set()
        for k in cp:
            a, n = clips.get(k, (None, ""))
            s.add(WHO.get(a, "o") if n == "ActingClip" else WHAT.get(n, ""))
        yield "".join(sorted(s)) or "-"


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
            if le(SCENE) not in b: continue
            nl = u32(b, 8); name = b[12:12 + nl].decode("latin1"); where = (os.path.basename(path)[7:-6], e.name)
            r = scene_tail(b)
            if not r: out.append((oid, name, *where, None, None)); continue
            if not r[0][2]: continue
            kinds = [u32(b, m.start() + 12) for m in re.finditer(re.escape(le(SAVE)), b) if m.start() + 16 <= len(b)]
            flags = ["V%d" % b.count(le(SOUND)), *(["S"] if 1 in kinds else []), *(["M"] if 0 in kinds else []),
                     *(["C"] if le(CREDITS) in b else []), *(["A"] if r[0][3] else [])]
            out.append((oid, name, *where, " ".join(flags), list(symbols(b, r[1]))))
    return out


if __name__ == "__main__":
    paths = [GAME] if GAME.endswith(".forge") else [p for p in sorted(glob.glob(os.path.join(GAME, "DataPC*.forge"))) if not re.search("Sounds|lod|DLC|_dlc|_Ext", p)]
    seen = {}
    with Pool(8) as q:
        for rows in q.imap_unordered(job, [(p, i, 8) for p in paths for i in range(8)]):
            for r in rows: seen.setdefault(r[0], r)
    rows = sorted(seen.values(), key=lambda r: r[1])
    for oid, name, fg, entry, flags, cps in rows:
        if cps is None: continue
        other = any("c" in s and "P" not in s and set(s) & set("ENo") for s in cps)
        print("%08x %s%-47s %-9s %-29s %-6s %s" % (oid, "!" if other else " ", name, fg, entry, flags, " ".join(cps)))
    print("%d cutscenes; not readable: %s" % (sum(r[5] is not None for r in rows), ", ".join(r[1] for r in rows if r[5] is None)), file=sys.stderr)
