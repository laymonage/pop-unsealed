"""Compares the converted objects of the PS3's files with those of the 360's, both already in the PC's form.

Usage: python tools/research/ps3_check.py X360_OUT PS3_OUT     two output folders of convert.py (sounds are not looked at)

Meshes have their vertices and triangles in another order. They count as equal when each draw group has the same triangles, a vertex being all
its bytes, when header, draw groups, and bone tables are the same, and when the vertex colours that an Entity has for the mesh belong to the same vertices.
"""
import concurrent.futures as cf
import os
import struct
import sys
from collections import Counter, defaultdict

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."))
import datafile  # noqa: E402
import forge  # noqa: E402
import objindex  # noqa: E402
import ps3  # noqa: E402

FORGES = ("DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge")
u32 = lambda b, o: struct.unpack_from("<I", b, o)[0]


def embedded(b, tag):
    sig, p = struct.pack("<I", tag), -1
    while (p := b.find(sig, p + 1)) >= 0:
        if p + 8 <= len(b) and (n := u32(b, p + 4)) >= 16 and p + 8 + n <= len(b):
            yield p + 8, n


def mesh(b):
    """-> [(vertices as bytes, [Counter of triangles per group])], rest"""
    out, rest = [], b
    for p, n in embedded(b, ps3.COMPILED_MESH):
        h = struct.unpack_from("<11I", b, p)
        stride, vb, ib, wide, na, nb = h[1], h[2], h[3], h[6], h[8], h[9]
        q = p + 44
        v = [b[q + i:q + i + stride] for i in range(0, vb, stride)]
        ix = struct.unpack_from(f"<{ib // (4 if wide else 2)}{'I' if wide else 'H'}", b, q + vb)
        groups = []
        for g in range(na):
            _, _, _, start, tris, _ = struct.unpack_from("<6I", b, q + vb + ib + 24 * g)
            c = Counter()
            for i in range(start, start + 3 * tris, 3):
                t = [v[ix[i + k]] for k in range(3)]
                k = t.index(min(t))
                c[b"".join(t[k:] + t[:k])] += 1
            groups.append(c)
        # the rest of it: header, groups without the last word (not initialized in the second kind), bone tables
        t = q + vb + ib
        fields = [h, [struct.unpack_from("<5I", b, t + 24 * g) for g in range(na + nb)]]
        t += 24 * (na + nb)
        for _ in range(na):
            fields.append(b[t:t + 7 + b[t + 2]])
            t += 7 + b[t + 2]
        out.append((v, groups, fields))
        rest = b[:p] + b[p + n:]
    return out, rest


def compare(task):
    a_path, b_path, i = task
    res, ex, miss = Counter(), defaultdict(list), []
    objs = []
    for path in (a_path, b_path):
        fg = forge.Forge.open(path)
        raw = fg.read(fg.entries[i])
        if raw[:8] != b"FILEDATA" or struct.unpack_from("<Q", raw, datafile.HEADER_SIZE)[0] != datafile.MAGIC:
            return res, ex, miss, {}, []
        d = {}
        for oid, obj in datafile.DataFile.parse(raw).objects:
            cid, name, _, at = objindex.envelope(obj, "<")
            if cid != ps3.SOUNDBAO:
                d[oid] = (cid, name, obj[at:], obj[:at])
        objs.append(d)
    a, b = objs
    miss = [(f"{o:#x}", (a.get(o) or b[o])[1], "only 360" if o in a else "only PS3") for o in a.keys() ^ b.keys()]
    meshes = {}
    for o in a.keys() & b.keys():
        cid, name, x, hx = a[o]
        _, _, y, hy = b[o]
        if cid == ps3.MESH:
            (mx, rx), (my, ry) = mesh(x), mesh(y)
            for (vx, _, _), (vy, _, _) in zip(mx, my):
                meshes[o] = (vx, vy)
            kind = "mesh: same triangles in each group" if [g for _, g, _ in mx] == [g for _, g, _ in my] else "mesh: other triangles"
            if rx != ry or [f for *_, f in mx] != [f for *_, f in my]:
                kind += ", other fields"
        elif cid == ps3.TEXTUREMAP:
            kind = "texture: same size and fields" if len(x) == len(y) and x[:83] == y[:83] and x[-60:] == y[-60:] else "texture: other fields"
        elif x == y and hx == hy:
            kind = "equal"
        else:
            kind = None
        if kind is None:
            continue
        res[kind] += 1
        if "other" in kind:
            ex[kind].append((name, f"{o:#x}"))
    colours = []
    for o in a.keys() & b.keys():
        cid, name, x, hx = a[o]
        y = b[o][2]
        if cid in (ps3.MESH, ps3.TEXTUREMAP) or (x == y and hx == b[o][3]):
            continue
        key = f"{cid:08x}: "
        if len(x) != len(y):
            key += "other size"
        else:
            u, w = bytearray(x), bytearray(y)
            for p, n in embedded(x, ps3.MESH_INSTANCE):
                if u32(x, p) == 3 and n > 16 and u32(x, p + 8) == n - 16:
                    if x[p:p + n] != y[p:p + n]:
                        colours.append(({u32(x, q) for q in range(max(0, p - 200), p)}, x[p + 16:p + n], y[p + 16:p + n]))  # the mesh's id is in there
                    u[p:p + n] = w[p:p + n] = bytes(n)
            key += "only the order of colours" if u == w else "other fields"
        res[key] += 1
        if "only" not in key:
            ex[key].append((name, f"{o:#x}"))
    return res, ex, miss, {o: (b"".join(x), b"".join(y)) for o, (x, y) in meshes.items()}, colours


def same_colours(task):
    """Does each vertex have the same colours in both?"""
    (vx, vy), sets = task
    out = Counter()
    for x, y in sets:
        for stride in (12, 28, 40):
            n = len(vx) // stride
            size = len(x) // n  # three colours for each vertex, one in the grass
            if len(vx) % stride == 0 and len(x) == size * n and size in (4, 12):
                pairs = [Counter((v[stride * i:stride * (i + 1)], c[size * i:size * (i + 1)]) for i in range(n)) for v, c in ((vx, x), (vy, y))]
                if pairs[0] == pairs[1]:
                    out["the same for each vertex"] += 1
                    break
        else:
            out[f"differ: {len(x)} bytes of colours, {len(vx)} of vertices"] += 1
    return out


def main(argv):
    tasks = []
    for n in FORGES:
        a, b = os.path.join(argv[0], n), os.path.join(argv[1], n)
        ea, eb = forge.Forge.open(a), forge.Forge.open(b)
        tasks += [(a, b, i) for i in range(len(ea.entries))]
        if wrong := [(x.name, f"{x.id:#x}", f"{y.id:#x}") for x, y in zip(ea.entries, eb.entries) if (x.name, x.id) != (y.name, y.id)]:
            print(f"{n}: {len(wrong)} entries have another id:", wrong[:12])
    res, ex, miss = Counter(), defaultdict(list), []
    with cf.ProcessPoolExecutor(8) as pool:
        meshes, sets, found = {}, defaultdict(list), []
        for r, e, m, vertices, colours in pool.map(compare, tasks):
            meshes.update(vertices)
            found += colours
            res += r
            miss += m
            for k, v in e.items():
                ex[k] += v
        for near, x, y in found:
            for o in near & meshes.keys() or {0}:
                sets[o].append((x, y))
        order = sum((c for c in pool.map(same_colours, [(meshes[o], v) for o, v in sets.items() if o in meshes], chunksize=8)), Counter())
    print("colours in another order:", dict(order), "mesh not found:", sum(len(v) for o, v in sets.items() if o not in meshes))
    for k, n in res.most_common():
        print(n, k, ex[k][:8] if k in ex else "")
    print("only in one:", miss[:10])


if __name__ == "__main__":
    main(sys.argv[1:])
