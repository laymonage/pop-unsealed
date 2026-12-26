"""Run the title-update's own Serialize code (out/x360/tu.pe) on DLC object bodies with tools/research/ppcemu.py.

The serializer struct is faked (+12 base, +16 cur, +20 end); allocators, id registries, locks and
the array-grow helpers are stubbed (they never touch the stream).  Objects are built by running the
class's real create/constructor function, and Serialize is the object's vtable slot +8.  Result per
object: bytes consumed from the body (after the 8-byte objId/classId) and, for DuelPackAddon, the
stream offset where DuelPack::Serialize (sub_82754CC0) returned.

Used by `python tools/research/dlcspec.py --emu`.
"""
from __future__ import annotations

import json
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
from ppcemu import Emu, EmuError, M32  # noqa: E402

ROOT = os.path.dirname(os.path.dirname(HERE))
IMG = open(os.path.join(ROOT, "out", "x360", "tu.pe"), "rb").read()
CT = json.load(open(os.path.join(ROOT, "out", "x360", "classes_tu.json")))
BYID = {int(v["id"], 16): (k, v) for k, v in CT.items()}
DUELPACK_SERIALIZE = 0x82754CC0


def make(e):
    def refill(e):
        raise EmuError("stream overrun at cur=%x" % e.m.u32(e.r[3] + 16))

    def rd(e, n, tag):
        ser = e.r[3] & M32
        cur = e.m.u32(ser + 16)
        e.log.append((cur - e.buf[0], n, e.cur_pc, tag))
        e.m.write(ser + 16, struct.pack(">I", cur + n))
        return cur

    def handle(e):                                   # sub_82A10470
        desc = e.r[6] & M32
        cur = rd(e, 4, "handle")
        idv = e.m.u32(cur)
        if idv and desc and (e.m.u32(desc) >> 14) & 1:
            raise EmuError("inline handle (desc flag 0x4000)")
        e.m.write(e.r[5] & M32, struct.pack(">I", idv))

    def idref(e):                                    # sub_821BAF68
        cur = rd(e, 4, "idref")
        e.m.write(e.r[5] & M32, e.m.read(cur, 4))

    def string(e, wide=False):                       # sub_829F11A8 / sub_829F1218
        ser = e.r[3] & M32
        cur = rd(e, 4, "strlen")
        n = e.m.u32(cur)
        if n:
            e.r[3] = ser
            rd(e, (n + 1) * (2 if wide else 1), "str")

    def create(e):                                   # sub_829FF138 / sub_829CD198: factory
        cid, oid = e.r[4] & M32, e.r[5] & M32
        k, v = BYID[cid]
        e.created.append(k)
        o = e.alloc(v["size"] + 64)
        e.call(int(v["create"], 16), (oid, o))
        e.r[3] = o

    def grow(e):                                     # sub_829EE2F8: array capacity grow
        arr, n, esz = e.r[3] & M32, e.r[4] & M32, e.r[5] & M32
        old, packed = e.m.u32(arr), e.m.u32(arr + 4)
        oc = (packed >> 4) & 0x3FFF
        d = e.alloc(max(n, 1) * max(esz, 4) + 16)
        if old and oc:
            e.m.write(d, e.m.read(old, oc * esz))
        e.m.write(arr, struct.pack(">I", d))
        e.m.write(arr + 4, struct.pack(">I", (packed & ~(0x3FFF << 4)) | ((n & 0x3FFF) << 4)))

    def memcpy(e):                                   # sub_82ADEF58
        d, s, n = e.r[3] & M32, e.r[4] & M32, e.r[5] & M32
        if e.buf[0] <= s < e.buf[1]:
            e.log.append((s - e.buf[0], n, e.lr, "memcpy"))
        e.m.write(d, e.m.read(s, n))

    def pow2(e):                                     # sub_828A0390 hash-table sizing (float math)
        n, p = max(32, (e.r[5] & M32) * 2), 32
        while p < n:
            p <<= 1
        e.r[3] = p

    alloc = lambda e: e.r.__setitem__(3, e.alloc((e.r[5] & M32) + 32))
    e.created = []
    S = e.stubs
    S[0x829E2AE0] = refill                           # stream refill: reaching it == overrun
    S[0x82A10470] = handle
    S[0x821BAF68] = idref
    S[0x829F11A8] = string
    S[0x829F1218] = lambda e: string(e, True)
    S[0x829FF138] = S[0x829CD198] = create
    S[0x829EE2F8] = grow
    S[0x82ADEF58] = memcpy
    S[0x828A0390] = pow2
    S[0x822028D8] = lambda e: e.r.__setitem__(3, e.alloc(64))      # id->object map slot
    S[0x829E8008] = lambda e: e.r.__setitem__(3, e.alloc((e.r[4] & M32) * (e.r[5] & M32) + 16)
                                              if (e.r[4] & M32) * (e.r[5] & M32) else 0)
    S[0x829B1750] = S[0x82AC7558] = lambda e: e.r.__setitem__(3, e.alloc((e.r[3] & M32) + 64))
    for a in (0x82AACC10, 0x82AACC18, 0x829D6568, 0x82A0AC38, 0x829E4028, 0x82A105D8, 0x82AB3C58,
              0x829F4BE8, 0x82A054C0, 0x829B31D8):   # locks, registries, pending-link queues, scope tracking
        S[a] = lambda e: None
    # global allocator object: G -> X -> Y -> vtable; slots 1 and 2 allocate
    X, Y, V = e.alloc(16), e.alloc(16), e.alloc(256)
    G = 0x82E90000 - 0x7C70
    e.m.write(G, struct.pack(">I", X))
    e.m.write(X, struct.pack(">I", Y))
    e.m.write(Y, struct.pack(">I", V))
    for k in range(64):
        e.m.write(V + 4 * k, struct.pack(">I", 0x90000000 + 4 * k))
        S[0x90000000 + 4 * k] = lambda e: None
    S[0x90000004] = S[0x90000008] = alloc

    def duelpack(e):                                 # wrap DuelPack::Serialize to note where it ends
        a = (e.r[3], e.r[4])
        S.pop(DUELPACK_SERIALIZE)
        e.call(DUELPACK_SERIALIZE, a)
        S[DUELPACK_SERIALIZE] = duelpack
        e.boundary = e.m.u32((a[1] & M32) + 16) - e.buf[0]

    S[DUELPACK_SERIALIZE] = duelpack


def run_one(name, body):
    e = Emu(IMG)
    e.boundary = None
    make(e)
    v = CT[name]
    obj = e.alloc(v["size"] + 64)
    e.call(int(v["create"], 16), (0, obj))           # real constructor
    ser = e.alloc(0x100)
    base = e.alloc(len(body) + 0x100)
    e.m.write(base, body)
    e.m.write(ser + 12, struct.pack(">III", base, base + 8, base + len(body)))
    e.buf = (base, base + len(body) + 0x100)
    vt = e.m.u32(obj)
    e.run(e.m.u32(vt + 8), (obj, ser))               # Serialize = vtable slot +8
    return e.m.u32(ser + 16) - base, e.boundary, e


def run_all(objs):
    out = {}
    for name, oid, nm, body in objs:
        try:
            used, boundary, e = run_one(name, body)
            out[oid] = {"consumed": used, "boundary": boundary, "created": sorted(set(e.created))}
        except EmuError as ex:
            out[oid] = {"consumed": "ERR %s" % ex, "boundary": None}
    return out
