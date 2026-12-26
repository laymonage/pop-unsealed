"""Compare what the PC game actually read with what the converter wrote.

Inputs:
  trace    binary from the PC loader (env UNSEALED_OBJTRACE, see src/core/diag.cpp): 20-byte records
           u8 depth, u8 thread tag, u8 fn, u8 0, u32 objId, u32 classId, u32 pos0, u32 pos1.
           A top-level object (depth 0) is read from its own payload, so pos0 = 0 there and
           pos1 = bytes consumed. Records are written when a read returns (children first).
  extents  out/pc/extents.jsonl from convert.py: per top-level object
           {"forge","id","c","n","nest":[[start,end,classId,objId,depth],...]} in PC body offsets.

For every traced top-level object that the converter produced, reports whether the consumed
length equals n. For mismatches, finds the first nested object whose extent differs and blames
its class. A class that over- or under-reads at the deepest level is a layout difference
between the PC (disc-era) and title-update builds.

Usage: python tools/research/pcobjcmp.py TRACE [--extents out/pc/extents.jsonl] [--show N]
"""
import argparse, collections, json, os, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))


def class_names():
    names = {}
    p = os.path.join(ROOT, "out", "x360", "classes_tu.json")
    if os.path.exists(p):
        for k, v in json.load(open(p)).items():
            names[int(v["id"], 16)] = k
    return names


def read_trace(path):
    """Yields (top, nested) per top-level read; nested = [(start,end,classId,objId,depth)]."""
    d = open(path, "rb").read()
    pending = collections.defaultdict(list)  # thread tag -> nested records
    for i in range(0, len(d) - 19, 20):
        depth, tid, fn, _, oid, cid, p0, p1 = struct.unpack_from("<BBBBIIII", d, i)
        if depth == 0:
            yield (oid, cid, p1), sorted(pending.pop(tid, []))
        else:
            pending[tid].append((p0, p1, cid, oid, depth))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--extents", default=os.path.join(ROOT, "out", "pc", "extents.jsonl"))
    ap.add_argument("--show", type=int, default=10)
    a = ap.parse_args()
    names = class_names()
    nm = lambda c: names.get(c, "%08x" % c)
    ext = {}
    for line in open(a.extents):
        o = json.loads(line)
        ext[o["id"]] = o
    seen = ok = 0
    bad = []
    blame = collections.Counter()
    for (oid, cid, n), nested in read_trace(a.trace):
        e = ext.get(oid)
        if e is None or e["c"] != cid:
            continue
        seen += 1
        if n == e["n"]:
            ok += 1
            continue
        exp = sorted(tuple(x[:2]) + (x[2],) for x in e.get("nest", []))
        got = sorted((x[0], x[1], x[2]) for x in nested)
        culprit = None
        for g, x in zip(got, exp):
            if g != x:
                # deepest object starting at the same offset with a different end
                culprit = x if g[0] == x[0] else ("start", g, x)
                break
        if culprit is None and len(got) != len(exp):
            culprit = ("count", len(got), len(exp))
        key = nm(culprit[2]) if culprit and isinstance(culprit[0], int) else nm(cid) + " (top)"
        blame[key] += 1
        bad.append((oid, nm(cid), n, e["n"], culprit))
    print("traced DLC top-level objects: %d, exact: %d, mismatched: %d" % (seen, ok, len(bad)))
    for k, v in blame.most_common():
        print("  %5d  %s" % (v, k))
    for b in bad[: a.show]:
        print("  obj %08x %-28s read %d expected %d  first diff %s" % b)


if __name__ == "__main__":
    main()
