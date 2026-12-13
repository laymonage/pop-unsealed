"""Read a Windows minidump of a 32-bit x86 process (stdlib only).

Usage: python tools/dumpinfo.py DUMP                 summary: exception, faulting thread regs + stack scan,
                                                     other threads (eip + first 12 stack hits), modules
       python tools/dumpinfo.py DUMP --mem ADDR [LEN]   dword hex dump of captured memory (default 64 bytes)
       python tools/dumpinfo.py DUMP --thread TID       full registers + long stack scan of one thread
Import: d = load(path); d.read(addr, n) -> bytes or None; d.threads, d.modules, d.exception;
        d.where(addr) -> "module+off" / plain hex for the exe (absolute VAs) / None; d.stack_hits(t, limit, span).
Module names come from the module list; the exe is the module whose name ends with .exe (printed as plain hex).
"""
import struct, sys, bisect

REGS = ["Gs", "Fs", "Es", "Ds", "Edi", "Esi", "Ebx", "Edx", "Ecx", "Eax", "Ebp", "Eip", "SegCs", "EFlags", "Esp", "SegSs"]


class Dump:
    def __init__(self, data):
        self.d = data
        sig, ver, n, dirrva = struct.unpack_from("<4sIII", data, 0)
        assert sig == b"MDMP", "not a minidump"
        self.streams = {}
        for i in range(n):
            t, size, rva = struct.unpack_from("<III", data, dirrva + 12 * i)
            self.streams[t] = (rva, size)
        self.mem = []  # (start, size, file offset)
        self._memory_list()
        self._memory64()
        self.mem.sort()
        self._starts = [m[0] for m in self.mem]
        self.modules = self._modules()
        self.threads = self._threads()
        self.exception = self._exception()
        for t in self.threads:  # the thread list holds the dump-writer's context for the faulting thread
            if self.exception and t["tid"] == self.exception["tid"] and self.exception["ctx"]:
                t["ctx"] = self.exception["ctx"]
        self._mods_sorted = sorted(self.modules, key=lambda m: m["base"])

    def _str(self, rva):
        n, = struct.unpack_from("<I", self.d, rva)
        return self.d[rva + 4:rva + 4 + n].decode("utf-16-le", "replace")

    def _memory_list(self):
        if 5 not in self.streams: return
        rva = self.streams[5][0]
        n, = struct.unpack_from("<I", self.d, rva)
        for i in range(n):
            a, sz, off = struct.unpack_from("<QII", self.d, rva + 4 + 16 * i)
            self.mem.append((a, sz, off))

    def _memory64(self):
        if 9 not in self.streams: return
        rva = self.streams[9][0]
        n, base = struct.unpack_from("<QQ", self.d, rva)
        off = base
        for i in range(n):
            a, sz = struct.unpack_from("<QQ", self.d, rva + 16 + 16 * i)
            self.mem.append((a, sz, off))
            off += sz

    def _modules(self):
        out = []
        for t, stride in ((4, 108), (14, 24)):
            if t not in self.streams: continue
            rva = self.streams[t][0]
            if t == 14:  # header: size, entry size, count
                hs, es, n = struct.unpack_from("<III", self.d, rva); rva += 12; stride = es
            else:
                n, = struct.unpack_from("<I", self.d, rva); rva += 4
            for i in range(n):
                base, size, _, _, name = struct.unpack_from("<QIIII", self.d, rva + stride * i)
                out.append(dict(base=base, size=size, name=self._str(name), unloaded=(t == 14)))
        return out

    def _threads(self):
        out = []
        if 3 not in self.streams: return out
        rva = self.streams[3][0]
        n, = struct.unpack_from("<I", self.d, rva)
        for i in range(n):
            tid, susp, pc, pri, teb, ss, ssz, srva, csz, crva = struct.unpack_from("<IIIIQQIIII", self.d, rva + 4 + 48 * i)
            out.append(dict(tid=tid, teb=teb, stack=ss, stack_size=ssz, ctx=self._context(crva, csz)))
        return out

    def _context(self, rva, size):
        if size < 0xCC: return {}
        flags, = struct.unpack_from("<I", self.d, rva)
        vals = struct.unpack_from("<16I", self.d, rva + 0x8C)  # Gs..SegSs follow the 112-byte FP area
        c = dict(zip(REGS, vals))
        c["flags"] = flags
        c["Dr7"], = struct.unpack_from("<I", self.d, rva + 0x14)
        return c

    def _exception(self):
        if 6 not in self.streams: return None
        rva = self.streams[6][0]
        tid, _ = struct.unpack_from("<II", self.d, rva)
        code, fl, rec, addr, np = struct.unpack_from("<IIQQI", self.d, rva + 8)
        params = struct.unpack_from("<15Q", self.d, rva + 8 + 32)
        csz, crva = struct.unpack_from("<II", self.d, rva + 8 + 152)
        return dict(tid=tid, code=code, flags=fl, addr=addr, params=list(params[:np]), ctx=self._context(crva, csz))

    def read(self, addr, n):
        """Bytes at addr (may span adjacent captured ranges), or None if any part is not captured."""
        out = b""
        while n > 0:
            i = bisect.bisect_right(self._starts, addr) - 1
            if i < 0: return None
            s, sz, off = self.mem[i]
            if addr >= s + sz: return None
            k = min(n, s + sz - addr)
            out += self.d[off + addr - s:off + addr - s + k]
            addr += k; n -= k
        return out

    def module_at(self, addr):
        i = bisect.bisect_right([m["base"] for m in self._mods_sorted], addr) - 1
        if i >= 0:
            m = self._mods_sorted[i]
            if addr < m["base"] + m["size"]: return m
        return None

    def where(self, addr):
        m = self.module_at(addr)
        if not m: return None
        if m["name"].lower().endswith(".exe"): return "0x%X" % addr
        return "%s+0x%X" % (m["name"].replace("\\", "/").rsplit("/", 1)[-1], addr - m["base"])

    def stack_hits(self, t, limit=12, span=0x2000):
        esp = t["ctx"].get("Esp", 0)
        hits = []
        for a in range(esp, esp + span, 4):
            b = self.read(a, 4)
            if b is None: break
            v, = struct.unpack("<I", b)
            w = self.where(v)
            if w:
                hits.append((a, v, w))
                if len(hits) >= limit: break
        return hits

    def thread(self, tid):
        return next(t for t in self.threads if t["tid"] == tid)


def load(path):
    with open(path, "rb") as f:
        return Dump(f.read())


def regs(t):
    c = t["ctx"]
    return ["%s=%08X" % (r, c[r]) for r in REGS if r in c]


def print_hits(d, t, limit, span):
    for a, v, w in d.stack_hits(t, limit, span):
        print("  [esp+%04X] %08X = %s" % (a - t["ctx"]["Esp"], v, w))


def summary(d):
    e = d.exception
    if e:
        print("exception tid=%d code=%08X addr=%08X (%s) params=%s" % (
            e["tid"], e["code"], e["addr"], d.where(e["addr"]) or "?", [hex(p) for p in e["params"]]))
        if e["code"] == 0xC0000005 and len(e["params"]) >= 2:
            print("  access violation: %s at 0x%X" % ({0: "read", 1: "write", 8: "DEP"}.get(e["params"][0], "?"), e["params"][1]))
    ft = next((t for t in d.threads if e and t["tid"] == e["tid"]), None)
    if ft:
        c = ft["ctx"]
        print("faulting thread %d eip=%08X (%s)" % (ft["tid"], c.get("Eip", 0), d.where(c.get("Eip", 0)) or "?"))
        print("  " + " ".join(regs(ft)))
        print_hits(d, ft, 10**6, 0x2000)
    for t in d.threads:
        if t is ft: continue
        eip = t["ctx"].get("Eip", 0)
        print("thread %d eip=%08X (%s)" % (t["tid"], eip, d.where(eip) or "?"))
        print_hits(d, t, 12, 0x2000)
    print("modules:")
    for m in sorted(d.modules, key=lambda m: m["base"]):
        print("  %08X %08X %s%s" % (m["base"], m["size"], m["name"], " (unloaded)" if m["unloaded"] else ""))


def main():
    a = sys.argv[1:]
    if not a: print(__doc__); return
    d = load(a[0])
    if "--mem" in a:
        i = a.index("--mem")
        addr = int(a[i + 1], 16)
        n = int(a[i + 2], 0) if len(a) > i + 2 else 64
        b = d.read(addr, n)
        if b is None: print("0x%X..+%d: NOT captured in dump" % (addr, n)); return
        b += b"\0" * (-len(b) % 4)
        for o in range(0, len(b), 16):
            ws = struct.unpack_from("<%dI" % (min(16, len(b) - o) // 4), b, o)
            print("%08X: %s" % (addr + o, " ".join("%08X" % w for w in ws)))
    elif "--thread" in a:
        t = d.thread(int(a[a.index("--thread") + 1], 0))
        print("thread %d teb=%X stack=%X+%X" % (t["tid"], t["teb"], t["stack"], t["stack_size"]))
        print("  " + " ".join(regs(t)))
        print_hits(d, t, 10**6, 0x8000)
    else:
        summary(d)


if __name__ == "__main__":
    main()
