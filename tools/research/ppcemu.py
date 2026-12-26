"""Minimal Xbox 360 (PowerPC, big-endian) integer interpreter for static RE of the
object deserializers in out/x360/tu.pe (flat image, file offset == RVA, base 0x82000000).

It is NOT a game emulator: it runs one function (e.g. a class's Serialize) on a fake serializer
whose buffer holds an object body, stubs the allocator/refill/registry helpers, and logs every
load from the buffer: (stream offset, width, pc).  Used by tools/research/dlcspec.py to cross-check the
hand-written deserialization spec against the real code.
"""
from __future__ import annotations

import struct

BASE = 0x82000000
M32 = 0xFFFFFFFF
M64 = 0xFFFFFFFFFFFFFFFF


class EmuError(Exception):
    pass


def sx(v, bits):
    v &= (1 << bits) - 1
    return v - (1 << bits) if v >> (bits - 1) else v


def mask(mb, me):
    if mb <= me:
        return ((1 << (me - mb + 1)) - 1) << (31 - me)
    m = (M32 >> mb) | ((M32 << (31 - me)) & M32)
    return m & M32


def rotl32(v, n):
    n &= 31
    v &= M32
    return ((v << n) | (v >> (32 - n))) & M32 if n else v


class Mem:
    def __init__(self, image: bytes):
        self.img = image
        self.pages = {}

    def _page(self, a, create):
        p = a >> 12
        pg = self.pages.get(p)
        if pg is None:
            off = (p << 12) - BASE
            if 0 <= off < len(self.img):
                pg = bytearray(self.img[off:off + 4096].ljust(4096, b"\0"))
                self.pages[p] = pg
            elif create:
                pg = bytearray(4096)
                self.pages[p] = pg
        return pg

    def read(self, a, n):
        out = bytearray()
        while n:
            pg = self._page(a, False)
            o = a & 4095
            k = min(n, 4096 - o)
            out += pg[o:o + k] if pg is not None else bytes(k)
            a += k
            n -= k
        return bytes(out)

    def write(self, a, b):
        i = 0
        while i < len(b):
            pg = self._page(a, True)
            o = a & 4095
            k = min(len(b) - i, 4096 - o)
            pg[o:o + k] = b[i:i + k]
            a += k
            i += k

    def u8(self, a): return self.read(a, 1)[0]
    def u16(self, a): return struct.unpack(">H", self.read(a, 2))[0]
    def u32(self, a): return struct.unpack(">I", self.read(a, 4))[0]
    def u64(self, a): return struct.unpack(">Q", self.read(a, 8))[0]


class Emu:
    HEAP = 0x40000000
    STACK = 0x7000F000
    TLS = 0x30000000
    SENT = 0xDEAD0000

    def __init__(self, image: bytes):
        self.m = Mem(image)
        self.r = [0] * 32
        self.f = [0] * 32          # raw 64-bit patterns
        self.cr = [0] * 8          # 4-bit fields lt gt eq so (lt = 8)
        self.lr = self.ctr = self.xer_ca = 0
        self.heap = self.HEAP
        self.stubs = {}
        self.buf = None            # (base, end) of the watched buffer
        self.log = []
        self.calls = []
        self.steps = 0
        self.trail = []
        self.callset = set()
        self.watch_pc = None
        self.m.write(self.TLS, struct.pack(">I", self.TLS + 0x1000))
        self.r[13] = self.TLS

    # -- helpers
    def alloc(self, n, align=16):
        self.heap = (self.heap + align - 1) & ~(align - 1)
        a = self.heap
        self.heap += max(n, 4)
        return a

    def ld(self, ea, n):
        ea &= M32
        data = self.m.read(ea, n)
        if self.buf and self.buf[0] <= ea < self.buf[1] and self.cur_pc not in self.nolog:
            self.log.append((ea - self.buf[0], n, self.cur_pc))
        return int.from_bytes(data, "big")

    def st(self, ea, v, n):
        self.m.write(ea & M32, (v & ((1 << (8 * n)) - 1)).to_bytes(n, "big"))

    nolog = set()
    cur_pc = 0

    def setcr(self, f, a, b, signed):
        if signed:
            a, b = sx(a, 32), sx(b, 32)
        else:
            a, b = a & M32, b & M32
        self.cr[f] = 8 if a < b else (4 if a > b else 2)

    def cr0(self, v):
        v32 = sx(v, 32)
        self.cr[0] = 8 if v32 < 0 else (4 if v32 > 0 else 2)

    def crbit(self, bi):
        return (self.cr[bi >> 2] >> (3 - (bi & 3))) & 1

    def setcrbit(self, bi, v):
        f, b = bi >> 2, 3 - (bi & 3)
        self.cr[f] = (self.cr[f] & ~(1 << b)) | (v << b)

    def ra0(self, ra):
        return 0 if ra == 0 else self.r[ra]

    def call_stub(self, pc):
        fn = self.stubs[pc]
        fn(self)
        return self.lr

    depth = 0
    lenient = True

    def call(self, pc, args=()):
        """Re-entrant call from inside a stub; registers/lr/ctr/cr are preserved."""
        saved = (list(self.r), self.lr, self.ctr, list(self.cr), self.cur_pc)
        self.depth += 1
        try:
            return self.run(pc, args)
        finally:
            self.depth -= 1
            self.r[:], self.lr, self.ctr, self.cr[:], self.cur_pc = saved[0], saved[1], saved[2], saved[3], saved[4]

    def run(self, pc, args=(), maxsteps=20_000_000):
        for i, a in enumerate(args):
            self.r[3 + i] = a & M64
        if self.depth == 0:
            self.r[1] = self.STACK
        else:
            self.r[1] = (self.r[1] - 0x800) & M32
        self.lr = self.SENT
        r = self.r
        m = self.m
        while True:
            if pc == self.SENT:
                return r[3] & M32
            if pc in self.stubs:
                self.cur_pc = pc
                pc = self.call_stub(pc)
                continue
            if 0x82CC4000 <= pc < 0x82CC5E00:    # kernel import thunks: no-op returning 0
                r[3] = 0
                pc = self.lr
                continue
            self.steps += 1
            if self.steps > maxsteps:
                raise EmuError("step limit")
            if not (BASE <= pc < BASE + len(m.img)):
                raise EmuError("pc out of image %#x" % pc)
            self.cur_pc = pc
            w = struct.unpack_from(">I", m.img, pc - BASE)[0]
            if (pc >> 12) in m.pages:
                w = m.u32(pc)
            npc = pc + 4
            op = w >> 26
            rt = (w >> 21) & 31
            ra = (w >> 16) & 31
            rb = (w >> 11) & 31
            imm = w & 0xFFFF
            simm = sx(imm, 16)
            if op == 14:
                r[rt] = (self.ra0(ra) + simm) & M64
            elif op == 15:
                r[rt] = (self.ra0(ra) + (simm << 16)) & M64
            elif op == 12 or op == 13:
                t = r[ra] + simm
                self.xer_ca = 1 if (t & M32) < (r[ra] & M32) and simm >= 0 or ((r[ra] & M32) + (simm & M32) > M32 and simm < 0) else 0
                self.xer_ca = 1 if ((r[ra] & M32) + (simm & M32)) > M32 else 0
                r[rt] = t & M64
                if op == 13:
                    self.cr0(r[rt])
            elif op == 7:
                r[rt] = (sx(r[ra], 32) * simm) & M64
            elif op == 8:
                r[rt] = (simm - r[ra]) & M64
                self.xer_ca = 1 if (simm & M32) >= (r[ra] & M32) else 0
            elif op == 10:
                self.setcr(rt >> 2, r[ra], imm, False)
            elif op == 11:
                self.setcr(rt >> 2, r[ra], simm, True)
            elif op == 16:
                bo, bi = rt, ra
                bd = sx(w & 0xFFFC, 16)
                ok = True
                if not (bo & 4):
                    self.ctr = (self.ctr - 1) & M64
                    ok = ok and ((self.ctr != 0) != bool(bo & 2))
                if not (bo & 16):
                    ok = ok and (self.crbit(bi) == bool(bo & 8))
                if w & 1:
                    self.lr = npc
                if ok:
                    npc = (bd if w & 2 else pc + bd) & M32
            elif op == 18:
                li = sx(w & 0x3FFFFFC, 26)
                if w & 1:
                    self.lr = npc
                    self.trail.append((pc, (li if w & 2 else pc + li) & M32))
                    self.callset.add(self.trail[-1][1])
                    if len(self.trail) > 12: del self.trail[0]
                npc = (li if w & 2 else pc + li) & M32
            elif op == 19:
                xo = (w >> 1) & 0x3FF
                if xo == 16 or xo == 528:
                    bo, bi = rt, ra
                    ok = True
                    if xo == 16 and not (bo & 4):
                        self.ctr = (self.ctr - 1) & M64
                        ok = ok and ((self.ctr != 0) != bool(bo & 2))
                    if not (bo & 16):
                        ok = ok and (self.crbit(bi) == bool(bo & 8))
                    tgt = (self.lr if xo == 16 else self.ctr) & ~3 & M32
                    if w & 1:
                        self.lr = npc
                        self.trail.append((pc, tgt))
                        self.callset.add(tgt)
                        if len(self.trail) > 12: del self.trail[0]
                    if ok:
                        npc = tgt
                elif xo == 193:   # crxor
                    self.setcrbit(rt, self.crbit(ra) ^ self.crbit(rb))
                elif xo == 449:   # cror
                    self.setcrbit(rt, self.crbit(ra) | self.crbit(rb))
                elif xo == 257:   # crand
                    self.setcrbit(rt, self.crbit(ra) & self.crbit(rb))
                elif xo == 289:   # creqv
                    self.setcrbit(rt, 1 - (self.crbit(ra) ^ self.crbit(rb)))
                elif xo == 150:
                    pass
                else:
                    raise EmuError("op19 xo %d at %#x" % (xo, pc))
            elif op == 20:   # rlwimi
                sh, mb, me = rb, (w >> 6) & 31, (w >> 1) & 31
                mk = mask(mb, me)
                r[ra] = ((rotl32(r[rt], sh) & mk) | (r[ra] & M32 & ~mk)) & M32
                if w & 1: self.cr0(r[ra])
            elif op == 21:   # rlwinm
                sh, mb, me = rb, (w >> 6) & 31, (w >> 1) & 31
                r[ra] = rotl32(r[rt], sh) & mask(mb, me)
                if w & 1: self.cr0(r[ra])
            elif op == 23:   # rlwnm
                mb, me = (w >> 6) & 31, (w >> 1) & 31
                r[ra] = rotl32(r[rt], r[rb] & 31) & mask(mb, me)
            elif op == 24: r[ra] = (r[rt] | imm) & M64
            elif op == 25: r[ra] = (r[rt] | (imm << 16)) & M64
            elif op == 26: r[ra] = (r[rt] ^ imm) & M64
            elif op == 27: r[ra] = (r[rt] ^ (imm << 16)) & M64
            elif op == 28:
                r[ra] = r[rt] & imm
                self.cr0(r[ra])
            elif op == 29:
                r[ra] = r[rt] & (imm << 16)
                self.cr0(r[ra])
            elif op == 30:   # MD form
                xo = (w >> 2) & 7
                sh = rb | (((w >> 1) & 1) << 5)
                mbe = ((w >> 6) & 31) | (((w >> 5) & 1) << 5)
                v = r[rt]
                rot = ((v << sh) | (v >> (64 - sh))) & M64 if sh else v
                if xo == 0:      # rldicl
                    r[ra] = rot & (M64 >> mbe)
                elif xo == 1:    # rldicr
                    r[ra] = rot & ((M64 << (63 - mbe)) & M64)
                elif xo == 2:    # rldic
                    r[ra] = rot & (M64 >> mbe) & ((M64 << sh) & M64)
                elif xo == 3:    # rldimi
                    mk = (M64 >> mbe) & ((M64 << sh) & M64)
                    r[ra] = (rot & mk) | (r[ra] & ~mk & M64)
                else:
                    raise EmuError("op30 xo %d at %#x" % (xo, pc))
                if w & 1: self.cr0(r[ra])
            elif op == 31:
                self.op31(w, rt, ra, rb)
            elif op in (32, 33):
                ea = (self.ra0(ra) if op == 32 else r[ra]) + simm
                r[rt] = self.ld(ea, 4)
                if op == 33: r[ra] = ea & M64
            elif op in (34, 35):
                ea = (self.ra0(ra) if op == 34 else r[ra]) + simm
                r[rt] = self.ld(ea, 1)
                if op == 35: r[ra] = ea & M64
            elif op in (40, 41):
                ea = (self.ra0(ra) if op == 40 else r[ra]) + simm
                r[rt] = self.ld(ea, 2)
                if op == 41: r[ra] = ea & M64
            elif op == 42:
                r[rt] = sx(self.ld(self.ra0(ra) + simm, 2), 16) & M64
            elif op in (36, 37):
                ea = (self.ra0(ra) if op == 36 else r[ra]) + simm
                self.st(ea, r[rt], 4)
                if op == 37: r[ra] = ea & M64
            elif op in (38, 39):
                ea = (self.ra0(ra) if op == 38 else r[ra]) + simm
                self.st(ea, r[rt], 1)
                if op == 39: r[ra] = ea & M64
            elif op in (44, 45):
                ea = (self.ra0(ra) if op == 44 else r[ra]) + simm
                self.st(ea, r[rt], 2)
                if op == 45: r[ra] = ea & M64
            elif op == 46:
                ea = self.ra0(ra) + simm
                for k in range(rt, 32):
                    r[k] = self.ld(ea, 4); ea += 4
            elif op == 47:
                ea = self.ra0(ra) + simm
                for k in range(rt, 32):
                    self.st(ea, r[k], 4); ea += 4
            elif op == 58:
                ds = sx(w & 0xFFFC, 16)
                sub = w & 3
                if sub == 0:
                    r[rt] = self.ld(self.ra0(ra) + ds, 8)
                elif sub == 1:
                    ea = r[ra] + ds
                    r[rt] = self.ld(ea, 8); r[ra] = ea & M64
                else:
                    r[rt] = sx(self.ld(self.ra0(ra) + ds, 4), 32) & M64
            elif op == 62:
                ds = sx(w & 0xFFFC, 16)
                sub = w & 3
                if sub == 0:
                    self.st(self.ra0(ra) + ds, r[rt], 8)
                else:
                    ea = r[ra] + ds
                    self.st(ea, r[rt], 8); r[ra] = ea & M64
            elif op in (48, 50):      # lfs / lfd (raw copy; single kept as 32-bit pattern)
                n = 4 if op == 48 else 8
                self.f[rt] = self.ld(self.ra0(ra) + simm, n) | (n << 64)
            elif op in (52, 54):
                n = 4 if op == 52 else 8
                v = self.f[rt]
                self.st(self.ra0(ra) + simm, v & ((1 << (8 * n)) - 1), n)
            elif self.lenient and op in (3, 4, 5, 6, 56, 57, 59, 60, 61, 63):
                pass   # VMX / floating point: ignored (only reached from constructors)
            elif op == 3 or op == 2 or op == 4 or op == 5 or op == 6:
                raise EmuError("op %d (vmx/trap) at %#x: %#x" % (op, pc, w))
            else:
                raise EmuError("unhandled op %d at %#x: %#x" % (op, pc, w))
            r[0] &= M64
            pc = npc

    def op31(self, w, rt, ra, rb):
        r = self.r
        xo = (w >> 1) & 0x3FF
        rc = w & 1
        oe = xo & 0x200
        x9 = xo & 0x1FF
        pc = self.cur_pc
        if xo == 0 or xo == 32:
            self.setcr(rt >> 2, r[ra], r[rb], xo == 0)
        elif x9 == 266:
            r[rt] = (r[ra] + r[rb]) & M64
        elif x9 == 40:
            r[rt] = (r[rb] - r[ra]) & M64
        elif x9 == 8:   # subfc
            r[rt] = (r[rb] - r[ra]) & M64
            self.xer_ca = 1 if (r[rb] & M32) >= (r[ra] & M32) else 0
        elif x9 == 10:  # addc
            self.xer_ca = 1 if (r[ra] & M32) + (r[rb] & M32) > M32 else 0
            r[rt] = (r[ra] + r[rb]) & M64
        elif x9 == 138:  # adde
            c = (r[ra] & M32) + (r[rb] & M32) + self.xer_ca
            self.xer_ca = 1 if c > M32 else 0
            r[rt] = (r[ra] + r[rb] + 0) & M64 if False else c & M32
        elif x9 == 136:  # subfe
            c = (~r[ra] & M32) + (r[rb] & M32) + self.xer_ca
            self.xer_ca = 1 if c > M32 else 0
            r[rt] = c & M32
        elif x9 == 202:  # addze
            c = (r[ra] & M32) + self.xer_ca
            self.xer_ca = 1 if c > M32 else 0
            r[rt] = c & M32
        elif x9 == 104:
            r[rt] = (-r[ra]) & M64
        elif x9 == 235:
            r[rt] = (sx(r[ra], 32) * sx(r[rb], 32)) & M32
        elif x9 == 75:
            r[rt] = ((sx(r[ra], 32) * sx(r[rb], 32)) >> 32) & M32
        elif x9 == 11:
            r[rt] = (((r[ra] & M32) * (r[rb] & M32)) >> 32) & M32
        elif x9 == 459:
            b = r[rb] & M32
            r[rt] = ((r[ra] & M32) // b) if b else 0
        elif x9 == 491:
            b = sx(r[rb], 32)
            r[rt] = (int(sx(r[ra], 32) / b) & M32) if b else 0
        elif xo == 28: r[ra] = r[rt] & r[rb]
        elif xo == 444: r[ra] = r[rt] | r[rb]
        elif xo == 316: r[ra] = r[rt] ^ r[rb]
        elif xo == 124: r[ra] = ~(r[rt] | r[rb]) & M64
        elif xo == 476: r[ra] = ~(r[rt] & r[rb]) & M64
        elif xo == 60: r[ra] = r[rt] & ~r[rb] & M64
        elif xo == 412: r[ra] = (r[rt] | ~r[rb]) & M64
        elif xo == 284: r[ra] = ~(r[rt] ^ r[rb]) & M64
        elif xo == 24:
            s = r[rb] & 63
            r[ra] = ((r[rt] << s) & M32) if s < 32 else 0
        elif xo == 536:
            s = r[rb] & 63
            r[ra] = ((r[rt] & M32) >> s) if s < 32 else 0
        elif xo == 792:
            s = r[rb] & 63
            v = sx(r[rt], 32)
            r[ra] = (v >> min(s, 31)) & M64 if s < 32 else (-1 if v < 0 else 0) & M64
        elif xo == 824:
            v = sx(r[rt], 32)
            r[ra] = (v >> rb) & M64
            self.xer_ca = 1 if v < 0 and rb and (v & ((1 << rb) - 1)) else 0
        elif xo == 26:
            v = r[rt] & M32
            r[ra] = 32 - v.bit_length()
        elif xo == 922: r[ra] = sx(r[rt], 16) & M64
        elif xo == 954: r[ra] = sx(r[rt], 8) & M64
        elif xo == 986: r[ra] = sx(r[rt], 32) & M64
        elif xo == 23: r[rt] = self.ld(self.ra0(ra) + r[rb], 4)
        elif xo == 55:
            ea = r[ra] + r[rb]; r[rt] = self.ld(ea, 4); r[ra] = ea & M64
        elif xo == 87: r[rt] = self.ld(self.ra0(ra) + r[rb], 1)
        elif xo == 279: r[rt] = self.ld(self.ra0(ra) + r[rb], 2)
        elif xo == 343: r[rt] = sx(self.ld(self.ra0(ra) + r[rb], 2), 16) & M64
        elif xo == 21: r[rt] = self.ld(self.ra0(ra) + r[rb], 8)
        elif xo == 151: self.st(self.ra0(ra) + r[rb], r[rt], 4)
        elif xo == 183:
            ea = r[ra] + r[rb]; self.st(ea, r[rt], 4); r[ra] = ea & M64
        elif xo == 215: self.st(self.ra0(ra) + r[rb], r[rt], 1)
        elif xo == 407: self.st(self.ra0(ra) + r[rb], r[rt], 2)
        elif xo == 149: self.st(self.ra0(ra) + r[rb], r[rt], 8)
        elif xo == 20 or xo == 84:   # lwarx / ldarx
            r[rt] = self.ld(self.ra0(ra) + r[rb], 4 if xo == 20 else 8)
        elif xo == 150:              # stwcx.
            self.st(self.ra0(ra) + r[rb], r[rt], 4)
            self.cr[0] = 2
        elif xo == 339:
            spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5)
            r[rt] = {8: self.lr, 9: self.ctr, 1: 0}.get(spr, 0)
        elif xo == 467:
            spr = ((w >> 16) & 31) | (((w >> 11) & 31) << 5)
            if spr == 8: self.lr = r[rt] & M32
            elif spr == 9: self.ctr = r[rt] & M64
        elif xo in (83, 146, 178):
            if xo == 83: r[rt] = 0
        elif xo == 19:
            r[rt] = 0
        elif xo in (54, 982, 1014, 598, 854, 86, 246, 278, 470, 22):
            pass   # cache hints / sync
        elif self.lenient and xo in (6, 7, 38, 39, 71, 103, 135, 167, 199, 231, 359, 487, 519, 551, 647, 679, 711, 12, 44, 76, 268, 524, 772):
            pass
        else:
            raise EmuError("op31 xo %d at %#x: %#x" % (xo, pc, w))
        if rc and x9 in (266, 40, 235, 459, 491, 104) :
            self.cr0(r[rt])
        elif rc and xo in (28, 444, 316, 124, 476, 60, 412, 284, 24, 536, 792, 824, 26, 922, 954, 986):
            self.cr0(r[ra])
        if rc and xo == 150:
            pass
