"""Condense what we learned from the Xbox 360 game into data/, so that converting the Epilogue needs only the DLC and the PC game.

The converter's knowledge about the DLC's objects comes from sources that nobody but a researcher has: traces of the recompiled
360 game (research/recomp/src/serial_trace.cpp), its main game's forges and the executables of both platforms. This script extracts the facts
that tools/convert.py and tools/shaders.py need. The result holds layouts, ids and numbers, no game content.

Writes
  data/objects.jsonl.xz   one line per DLC object: [id, body size, [width, count, ...], [nested extents], [id field offsets]]
                          (widths: tools/research/tracemap.py; extents [start, end, class, id, depth]: tools/research/nestmap.py)
  data/ids.jsonl.xz       [class, name, 360 id] of the main game's objects whose id differs on PC (convert.build_remap)
  data/tables.json        classes the PC exe lacks; sounds: values that the DLC changed ("changes": [entry, offset, old, new]),
                          layered sounds to copy from the PC game ("layers": the original's name), files that only the 360 main game has ("streams": forge entry and headers without the sound itself),
                          those that the PS3's DLC needs besides, from the PS3's main game ("ps3_streams"), and the PC game's stream files that
                          DLC sounds play ("pc_streams": bytes, sample rate, channels, samples); one shader key for each
                          scene setup that only the 360 main game has ("scene_keys"); SHA-256 of the DLC's files ("dlc_files" and "ps3_dlc_files", for tools/setup.py)

Inputs: out/traces (tracemap.py, nestmap.py, idfields.py), out/index (objindex.py, for both PC builds), out/x360/classes_tu.json,
out/pcexe/pc_class_ids.json, assets/base, assets/epilogue. See notes/ for how to make them.

Usage: python tools/gen_port_data.py STEAM_DIR GOG_DIR [PS3_DLC1_DIR PS3_MAIN_DIR]     without the PS3's folders "ps3_*" stay as they are
"""
from __future__ import annotations

import concurrent.futures as cf
import glob
import hashlib
import json
import lzma
import os
import sys
from collections import defaultdict

import audio
import datafile
import forge
import objindex
import portdata
import ps3
import shaders

ROOT = objindex.ROOT
INDEX = os.path.join(ROOT, "out", "index")


def rows(side, tag=None):
    return [r for r in objindex.load(INDEX, side, tag) if "id" in r]


def write_xz(name, items):
    text = "".join(json.dumps(x, separators=(",", ":")) + "\n" for x in items).encode()
    data = lzma.compress(text, preset=9 | lzma.PRESET_EXTREME)
    with open(os.path.join(portdata.DIR, name), "wb") as fh:
        fh.write(data)
    print(f"{name}: {len(items)} lines, {len(data) / 1e6:.2f} MB")


def objects(dlc):
    ids = {r["id"] for r in dlc}
    traces = os.path.join(ROOT, "out", "traces")
    nest = {}
    with open(os.path.join(traces, "nest.jsonl")) as fh:
        for r in map(json.loads, fh):
            nest[r["id"]] = r["nest"]
    with open(os.path.join(traces, "idfields.json")) as fh:
        fields = {int(k): sorted({o for o, _ in v}) for k, v in json.load(fh)["fields"].items()}
    out = []
    with open(os.path.join(traces, "o_all", "objmap.jsonl")) as fh:
        for d in map(json.loads, fh):
            if d["id"] in ids:
                out.append([d["id"], d["n"], d["m"], nest.get(d["id"], []), fields.get(d["id"], [])])
    missing = ids - {o[0] for o in out}
    if missing:
        sys.exit(f"{len(missing)} DLC objects have no map")
    return sorted(out)


def base_ids(base, pcs):
    def by_key(rs):
        d = defaultdict(set)
        for r in rs:
            d[r["c"], r["name"]].add(r["id"])
        return d
    pcs = [by_key(p) for p in pcs]
    out = []
    for (c, name), ids in by_key(base).items():
        if len(ids) == 1 and any(len(p[c, name]) == 1 and p[c, name] != ids for p in pcs if (c, name) in p):
            out.append([c, name, next(iter(ids))])
    return sorted(out)


def missing_classes(dlc_objects, dlc):
    """Of the classes that the DLC uses, also nested ones"""
    with open(os.path.join(ROOT, "out", "x360", "classes_tu.json")) as fh:
        names = {int(v["id"], 16): k for k, v in json.load(fh).items()}
    with open(os.path.join(ROOT, "out", "pcexe", "pc_class_ids.json")) as fh:
        pc = set(json.load(fh))
    used = {r["c"] for r in dlc} | {n[2] for o in dlc_objects for n in o[3]}
    return {f"{c:#010x}": names[c] for c in sorted(used & names.keys() - pc)}


class Conv:                             # the parts of convert.Converter that audio.Sounds uses while it only collects
    stats = defaultdict(int)
    ps3 = None

    @staticmethod
    def problem(msg):
        print("problem:", msg)


def changes(snd, base, pc):
    """Values that the DLC changed in its copies of main-game sounds: object id -> [(entry, offset, old, new)]"""
    out = {}
    for oid, (name, body) in snd.bodies.items():
        if name in pc:
            variants = [audio.parse(b, "<")[2] for _, b in sorted(pc[name].items())]
            if any(v != variants[0] for v in variants):
                sys.exit(f"{name}: the PC's variants differ, the converter would have to choose")
            if ch := audio.dlc_changes(audio.normalized(body), [audio.normalized(b) for b in base.get(name, {}).values()], variants[0]):
                out[oid] = ch
    return out


def layers(snd, base_rows, on_pc):
    """Layered memory sounds that copy a main-game sound under another id: object id -> name of the original."""
    same = lambda b: (b[0x2C:0x3C], b[0x40:])      # all but version, GUID, id and +0x3c
    todo = [(oid, lang, b) for oid, (_, body) in snd.bodies.items() if oid not in on_pc for lang, b in audio.parse(body)[2]
            if b and b[0x20] == 0x20 and audio.be32(b, 0x2C) == 6 and (audio.be32(b, 0x28), audio.LANG_PREFIX.get(lang)) not in snd.streams]
    out = {}
    near = {r["name"] for r in base_rows if r["c"] == audio.SOUNDBAO and any(len(h) <= r["n"] < len(h) + 200 for _, _, h in todo)}
    for name, bodies in sorted(audio.load_variants(base_rows, near, objindex.X360_DIR).items()):
        entries = [e for body in bodies.values() for e in audio.parse(body)[2]]
        for oid, lang, h in todo:
            if any(l == lang and len(b) == len(h) and same(b) == same(h) for l, b in entries):
                out.setdefault(oid, name)
    return out


def stream_entries(pc_dir):
    """{entry name: (forge, entry)} of the PC game's stream files"""
    return {e.name: (f, e) for path in sorted(glob.glob(os.path.join(glob.escape(pc_dir), "DataPC_StreamedSounds*.forge"))) if not objindex.is_ours(path)
            for f in [forge.Forge.open(path)] for e in f.entries if "_BAO_0x" in e.name}


def pc_streams(snd, pc_dir, on_pc):
    """What the converter has to know about the PC game's stream files that DLC sounds play and that no sound of the PC game describes"""
    have, headers, out = stream_entries(pc_dir), snd.pc_sound_headers(), {}
    for oid, (_, body) in snd.bodies.items():
        if oid in on_pc:
            continue
        for lang, b in audio.parse(body)[2]:
            if b and b[0x20] == 0x20 and audio.be32(b, 0x2C) == 1:
                rid, pre = audio.be32(b, 0x44), audio.LANG_PREFIX.get(lang)
                name = f"{pre}_BAO_0x{rid:08x}"
                if (rid not in snd.by_bao or snd.by_bao[rid] in on_pc) and (rid, pre) not in snd.streams and (rid, lang) not in headers and name in have:
                    f, e = have[name]
                    data = f.read(e)[0x1B8 + 40:]
                    out[name] = [len(data), *audio.ogg_info(data)]
    return out


def streams(snd, pc_dir, on_pc, base_dir, known=()):
    """Stream files that DLC sounds use and that only the console's main game has. known: names that are not needed again"""
    have = {(int(rid, 16), pre) for pre, _, rid in (n.partition("_BAO_0x") for n in stream_entries(pc_dir))}
    forges = {pre: fname for (_, pre), (fname, _, _) in snd.streams.items()}
    x360 = {ours: name for name, ours in snd.forges.items()}
    used = set()
    headers = snd.pc_sound_headers()
    for oid, (_, body) in snd.bodies.items():
        if oid in on_pc:
            continue
        for lang, b in audio.parse(body)[2]:
            if b and b[0x20] == 0x20 and audio.be32(b, 0x2C) == 1:
                key = audio.be32(b, 0x44), audio.LANG_PREFIX.get(lang)
                if key[0] not in snd.by_bao and key not in snd.streams and key not in have\
                        and (key[0], lang) not in headers and key[1] in forges:
                    if f"{key[1]}_BAO_0x{key[0]:08x}" not in known:
                        used.add(key)
    out = []
    for pre in sorted({p for _, p in used}):
        fg = forge.Forge.open(os.path.join(base_dir, forges[pre].replace("_dlc.forge", ".forge")))
        for e in fg.entries:
            p, _, rid = e.name.partition("_BAO_0x")
            if rid and (int(rid, 16), p) in used:
                out.append({"forge": x360[forges[pre]], "name": e.name, "id": e.id, "hash": e.hash, "unk16": e.unk16.hex(), "c": e.c,
                            "timestamp": e.timestamp, "tail": e.tail.hex(), "head": fg.read(e)[:0x1B8 + 40].hex()})
    return out


def ps3_streams(dlc, base, pc_dir, known):
    """-> "ps3_streams", "pc_streams" of the PS3's DLC"""
    conv = Conv()
    conv.ps3 = ps3.Ids()
    snd = audio.Sounds(conv, INDEX, pc_dir, os.path.join(ROOT, "out", "cache"), None)
    snd.collect(dlc, sorted(n for n in os.listdir(dlc) if n.endswith(".forge")))
    names = {r["name"] for r in rows("pc", objindex.pc_tag(pc_dir)) if r["c"] == audio.SOUNDBAO}
    on_pc = {oid for oid, (name, _) in snd.bodies.items() if name in names}
    return streams(snd, pc_dir, on_pc, base, known), pc_streams(snd, pc_dir, on_pc)


def scene_keys(pc_dir):
    """One key of each combination of scene variables that only the 360 main game's shader cache has."""
    have, out = set(), []
    pc = shaders.Cache(os.path.join(pc_dir, shaders.PC_CACHE))
    dlc = shaders.Cache(os.path.join(objindex.DLC_DIR, shaders.DLC_CACHE))
    base = shaders.Cache(os.path.join(objindex.X360_DIR, shaders.X360_CACHE))
    for new, keys in ((False, [*pc.index, *dlc.index]), (True, sorted(base.index))):
        for key in keys:
            s = shaders.scene(key)
            if s and s not in have:
                have.add(s)
                if new:
                    out.append(f"{key:016x}")
    return out


def dlc_files(folder):
    out = {}
    for n in sorted(os.listdir(folder)):
        with open(os.path.join(folder, n), "rb") as fh:
            out[n] = hashlib.file_digest(fh, "sha256").hexdigest()
    return out


def main(argv):
    if len(argv) not in (2, 4):
        sys.exit(__doc__)
    os.makedirs(portdata.DIR, exist_ok=True)
    argv, ps3_dirs = argv[:2], argv[2:]
    old = portdata.tables()
    dlc, base = rows("dlc"), rows("base")
    pcs = [rows("pc", objindex.pc_tag(d)) for d in argv]
    objs = objects(dlc)
    write_xz("objects.jsonl.xz", objs)
    write_xz("ids.jsonl.xz", base_ids(base, pcs))
    snd = audio.Sounds(Conv, INDEX, argv[0], os.path.join(ROOT, "out", "cache"), None)
    snd.collect(objindex.DLC_DIR, sorted(n for n in os.listdir(objindex.DLC_DIR) if n.startswith("Data360") and n.endswith(".forge")))
    want = {name for name, _ in snd.bodies.values()}
    with cf.ProcessPoolExecutor(3) as ex:
        base_v, *pc_v = ex.map(audio.load_variants, [base, *pcs], [want] * 3, [objindex.X360_DIR, *argv])
    ch = [changes(snd, base_v, v) for v in pc_v]
    if ch[0] != ch[1]:
        sys.exit("the changed values differ between the two PC builds")
    on_pc = {oid for oid, (name, _) in snd.bodies.items() if name in pc_v[0]}
    gaps = streams(snd, argv[0], on_pc, objindex.X360_DIR)
    ps3_gaps, ps3_pc = ps3_streams(*ps3_dirs, argv[0], {t["name"] for t in gaps}) if ps3_dirs else (old["sounds"]["ps3_streams"], old["sounds"]["pc_streams"])
    tables = {"missing_classes": missing_classes(objs, dlc),
              "sounds": {"changes": {str(k): v for k, v in sorted(ch[0].items())},
                         "layers": {str(k): v for k, v in sorted(layers(snd, base, on_pc).items())},
                         "streams": gaps,
                         "ps3_streams": ps3_gaps,
                         "pc_streams": dict(sorted((ps3_pc | pc_streams(snd, argv[0], on_pc)).items()))},
              "scene_keys": scene_keys(argv[0]),
              "dlc_files": dlc_files(objindex.DLC_DIR),
              "ps3_dlc_files": dlc_files(ps3_dirs[0]) if ps3_dirs else old["ps3_dlc_files"]}
    with open(os.path.join(portdata.DIR, "tables.json"), "w", newline="\n") as fh:
        json.dump(tables, fh, indent=1)
        fh.write("\n")
    print({k: len(v) for k, v in tables.items()}, {k: len(v) for k, v in tables["sounds"].items()})


if __name__ == "__main__":
    main(sys.argv[1:])
