"""Exact-match rate of converted DLC objects against the PC base objects with the same id.

The DLC forges carry copies of base-game objects.  After convert.py, objects of a
class that exist on PC under the same id should be byte-identical (modulo generated
ids and cooking noise).  Usage: python tools/research/pairmatch.py CLASS_ID [CLASS_ID ...] [--show N]
Reports exact bodies, and for the rest the first differing offset histogram.
"""
import collections, gzip, json, os, struct, sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import datafile, forge, objindex, convert

ROOT = convert.ROOT


def main():
    args = sys.argv[1:]
    show = 3
    if "--show" in args:
        i = args.index("--show"); show = int(args[i + 1]); del args[i:i + 2]
    want = {int(a, 16) for a in args}
    pc = {}
    for l in gzip.open(os.path.join(ROOT, "out/index/pc.jsonl.gz"), "rt"):
        d = json.loads(l)
        if "id" in d and d["c"] in want:
            pc.setdefault(d["id"], d)
    cache = {}

    def pcobj(r):
        key = (r["forge"], r["eid"])
        if key not in cache:
            fg = forge.Forge.open(os.path.join(objindex.PC_DIR, r["forge"]))
            e = [e for e in fg.entries if e.id == r["eid"]][0]
            cache[key] = datafile.DataFile.parse(fg.read(e)).objects
            if len(cache) > 4: cache.pop(next(iter(cache)))
        return cache[key][r["k"]][1]

    st = collections.Counter(); first = collections.Counter(); shown = collections.Counter()
    for fn in ("DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge"):
        p = os.path.join(ROOT, "out/pc", fn)
        if not os.path.exists(p): continue
        fg = forge.Forge.open(p)
        for e in fg.entries:
            raw = fg.read(e)
            if raw[:8] != b"FILEDATA": continue
            try:
                objs = datafile.DataFile.parse(raw).objects
            except ValueError:
                continue
            for oid, obj in objs:
                r = pc.get(oid)
                cid = struct.unpack_from("<I", obj)[0]
                if r is None or cid not in want: continue
                o = pcobj(r)
                if o == obj: st[cid, "exact"] += 1; continue
                st[cid, "diff"] += 1
                if len(o) != len(obj): st[cid, "size_differs"] += 1
                i = next((i for i in range(min(len(o), len(obj))) if o[i] != obj[i]), min(len(o), len(obj)))
                if len(o) == len(obj):
                    runs, j = [], 0
                    while j < len(o):
                        if o[j] != obj[j]:
                            k = j
                            while k < len(o) and o[k] != obj[k]: k += 1
                            runs.append((j, k - j)); j = k
                        else: j += 1
                    if shown[cid] < show: print("  diff runs (from start; len)", runs[:12], "n", len(runs), "end", len(o))
                    for a, b in runs: st[cid, "tail_diff" if a > len(o) - 80 else "mid_diff"] += 1
                if shown[cid] < show:
                    shown[cid] += 1
                    print(hex(cid), hex(oid), "first diff at", i, "sizes", len(obj), len(o))
                    print("  conv", obj[max(0, i - 8):i + 24].hex()); print("  pc  ", o[max(0, i - 8):i + 24].hex())
    for k, v in sorted(st.items()): print(hex(k[0]), k[1], v)


main()
