"""Makes data/ps3_ids.json.xz: which object id of the PS3's Epilogue is which of the Xbox 360's (for tools/ps3.py), and compares the two.

After ps3.to_x360 the objects of both versions differ in ids only, apart from the few things that are printed. So the ids are read off
where the two differ: at the places of u32 fields in the 360's swap maps, from objects with the same class and name, and from the
names of the sounds.

Usage: python tools/research/ps3_ids.py PS3_DIR [X360_DIR]     the folders with the nine forges
"""
import concurrent.futures as cf
import json
import lzma
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import datafile  # noqa: E402
import forge  # noqa: E402
import objindex  # noqa: E402
import portdata  # noqa: E402
import ps3  # noqa: E402
from convert_handlers import runs  # noqa: E402

FORGES = ("dlcworld.forge", "dlcworld_ext.forge", "lod_dlc.forge")
WORLDUNIT = 0x2CD00478  # lists of what to load, in another order


def entry_objects(task):
    path, i = task
    fg = forge.Forge.open(path)
    raw = fg.read(fg.entries[i])
    if raw[:8] != b"FILEDATA" or struct.unpack_from(">Q", raw, datafile.HEADER_SIZE)[0] != datafile.MAGIC:
        return []
    out = []
    for oid, obj in datafile.DataFile.parse(raw).objects:
        cid, name, _, at = objindex.envelope(obj, ">")
        out.append((oid, cid, name, obj[at:]))
    return out


def load(pool, folder):
    """{id: (class, name, body, entry)}"""
    paths = [os.path.join(folder, n) for n in os.listdir(folder) if n.lower().split("_", 1)[-1] in FORGES]
    tasks = [(p, i) for p in sorted(paths, key=str.lower) for i in range(len(forge.Forge.open(p).entries))]
    out = {}
    for (p, i), objs in zip(tasks, pool.map(entry_objects, tasks)):
        for oid, cid, name, body in objs:
            out.setdefault(oid, (cid, name, body, (os.path.basename(p).lower().split("_", 1)[-1], i)))
    return out


def words(a, b, m):
    """The u32 fields of two bodies with the same map"""
    for q, w, k, size in runs(m):
        if w == 4:
            yield from zip(struct.unpack_from(f">{k}I", a, q), struct.unpack_from(f">{k}I", b, q))


def main(argv):
    with cf.ProcessPoolExecutor(6) as pool:
        p, x = load(pool, argv[0]), load(pool, argv[1] if len(argv) > 1 else objindex.DLC_DIR)
    maps = {oid: (n, m, f or ()) for oid, n, m, _, f in portdata.lines("objects.jsonl.xz")}
    # which object is which: the same id, or class and name (the entry decides between several)
    named = defaultdict(list)
    for oid, (cid, name, _, where) in x.items():
        if oid not in p:
            named[cid, name].append((oid, where))
    pair = {}
    for oid, (cid, name, _, where) in p.items():
        if oid in x:
            pair[oid] = oid
        elif c := named.get((cid, name)):
            same = [o for o, w in c if w == where] or [o for o, _ in c]
            if len(same) == 1:
                pair[oid] = same[0]
    print(len(p), "objects on PS3,", len(x), "on the 360; without partner:", [f"{o:#x} {p[o][1]}" for o in p if o not in pair])
    votes, sure = defaultdict(Counter), {a for a, b in pair.items() if a != b}
    for a, b in pair.items():
        if a != b:
            votes[a][b] += 1
    bodies = {}
    for oid, other in pair.items():
        cid, name, body, _ = p[oid]
        if cid in (ps3.SOUNDBAO, ps3.TEXTUREMAP, ps3.LOCALIZATION):
            continue
        n, m, f = maps[other]
        a, b = x[other][2], ps3.to_x360(cid, body, m)
        if len(a) != len(b):
            print(f"size: {oid:#x} {name} {len(a)} {len(b)}")
            continue
        bodies[oid] = (cid, name, a, b, m, f)
        if cid in (ps3.MESH, WORLDUNIT):
            continue
        for q in (0, *f):
            u, v = struct.unpack_from(">I", a, q)[0], struct.unpack_from(">I", b, q)[0]
            if u != v:
                votes[v][u] += 1
                sure.add(v)
        for u, v in words(a, b, m):
            if u != v:
                votes[v][u] += 1
    # a block counts when it belongs to nested objects: very many ids
    blocks, single, odd = defaultdict(Counter), {}, []
    for v, c in votes.items():
        for u in c:
            if u & 0x3FFF == v & 0x3FFF:
                blocks[v >> 14][u >> 14] += 1
    blocks = {k: c.most_common(1)[0][0] for k, c in blocks.items() if sum(c.values()) >= 1000}
    # a value that also occurs where nothing changed is no id there
    common = Counter(u for cid, _, a, b, m, _ in bodies.values() if cid != ps3.MESH for u, v in words(a, b, m) if u == v)
    uses = Counter(v >> 14 for v in common)
    print("blocks", {f"{k << 14:#x}": (f"{v << 14:#x}", "other uses", uses[k]) for k, v in blocks.items()})
    blocks = {k: v for k, v in blocks.items() if uses[k] < 5}
    for v, c in votes.items():
        u, n = c.most_common(1)[0]
        if len(c) > 1:
            odd.append((f"{v:#x}", {f"{a:#x}": k for a, k in c.items()}))
        if blocks.get(v >> 14, -1) << 14 | v & 0x3FFF == u:
            continue
        if v in sure or v in p or v >> 14 in blocks or u & 0x3FFF == v & 0x3FFF:
            single[v] = u
        else:
            odd.append((f"{v:#x}", f"{u:#x}", "not taken for an id"))
    # links of the sounds to main-game sounds that the DLC does not have. First where one link is left on both sides, then several in the
    # order of their ids: only the set of an object's links matters, and all objects must agree
    known = ps3.Ids({"blocks": blocks, "ids": single, "fields": ()})
    links = [[struct.unpack_from(f">{struct.unpack_from('>I', o[2], 12)[0]}I", o[2], 16) for o in (p[v], x[u])]
             for v, u in pair.items() if p[v][0] == ps3.SOUNDBAO]
    found, most = {}, 1
    while most < 100:
        new = {}
        for v, u in links:
            v = [found.get(i, known.get(i)) for i in v]
            extra, lost = sorted(i for i in v if i not in u), sorted(i for i in u if i not in v)
            if len(extra) == len(lost) and 0 < len(lost) <= most and not new.keys() & set(extra):
                new.update(zip(extra, lost))
        most = 1 if new else most + 1
        found.update(new)
    wrong = [i for i, (v, u) in enumerate(links) if {found.get(i, known.get(i)) for i in v} != set(u)]
    lacking = [i for i in wrong if len(links[i][0]) == len(links[i][1])]
    print("links of sounds that do not fit:", len(lacking), "; fewer on the PS3 (it streams the data):", len(wrong) - len(lacking))
    single.update(found)
    print(len(found), "ids from links of sounds")
    same = {v for v in single if v in common}
    print(len(single), "single ids,", len(same), "of them only in id fields; doubtful:", len(odd), odd)
    print("ids that are something else on the 360:", len([v for v in single if v in x]))
    table = {"blocks": sorted(blocks.items()), "ids": sorted((v, u) for v, u in single.items() if v not in same),
             "fields": sorted((v, u) for v, u in single.items() if v in same)}
    with lzma.open(os.path.join(portdata.DIR, "ps3_ids.json.xz"), "wt") as fh:
        json.dump(table, fh, separators=(",", ":"))
    # what is left
    conv, left, ex = ps3.Ids(table), Counter(), defaultdict(list)
    for oid, (cid, name, a, b, m, f) in bodies.items():
        c = conv.body(cid, b, m, f)
        if a == c:
            left["equal"] += 1
            continue
        kinds = {w for q, w, k, n in runs(m) if a[q:q + n] != c[q:q + n]}
        key = f"{cid:08x}", "only blobs" if kinds == {254} else f"codes {sorted(kinds)}"
        left[key] += 1
        if len(ex[key]) < 4:
            q = next(i for i in range(len(a)) if a[i] != c[i])
            ex[key].append((name, f"{oid:#x}", q, a[max(0, q - 4):q + 12].hex(" ", 4), c[max(0, q - 4):q + 12].hex(" ", 4)))
    for key, n in left.most_common():
        print(n, key, ex[key])


if __name__ == "__main__":
    main(sys.argv[1:])
