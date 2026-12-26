"""Tiny static RE helper for the decrypted PC exe dump (out/pcexe/pop_dump.exe).

The dump has file offset == RVA, image base 0x400000, so VA - 0x400000 = offset.
Import names come from the on-disk exe's (intact) import directory, IAT 0x925000..0x9254c4.

Usage as a library:
    from pcre import *
    s = find_str(b"scimitar.ini")       # -> [VA, ...]
    xr = xrefs(s[0])                     # code VAs whose instruction bytes contain imm32 == VA
    f = func_start(xr[0])                # heuristic (int3/nop padding before function)
    print(dis(f, 40))                    # compact disasm with string/import annotations
    callers(f)                           # VAs of E8/E9 rel32 calls/jumps to f
CLI:
    python tools/research/pcre.py str  TEXT        # find string, list xrefs + containing functions
    python tools/research/pcre.py dis  VA [N]      # disassemble N instructions
    python tools/research/pcre.py fn   VA          # disassemble whole function containing VA (until ret+pad)
    python tools/research/pcre.py xref VA          # imm32 refs + call refs
"""
import os, re, struct, sys
import capstone
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import games

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
DUMP = os.path.join(ROOT, "out", "pcexe", "pop_dump.exe")
GAME_EXE = os.path.join(games.STEAM, "PrinceOfPersia_Launcher.exe")
BASE = 0x400000
IMG = open(DUMP, "rb").read()
TEXT = (0x401000, 0x401000 + 0x924000)
MD = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)


def _imports():
    m = {}
    try:
        import pefile
        p = pefile.PE(GAME_EXE, fast_load=True)
        p.parse_data_directories([1])
        for e in p.DIRECTORY_ENTRY_IMPORT:
            for i in e.imports:
                n = i.name.decode() if i.name else "#%d" % i.ordinal
                m[i.address] = e.dll.decode().split(".")[0] + "!" + n
    except Exception:
        pass
    return m


IMPORTS = _imports()


def u32(va):
    return struct.unpack_from("<I", IMG, va - BASE)[0]


def rd(va, n):
    return IMG[va - BASE: va - BASE + n]


def cstr(va, n=120):
    b = rd(va, n)
    z = b.find(b"\0")
    return b[: z if z >= 0 else n]


def is_str(va):
    if not (BASE + 0x925000 <= va < BASE + 0xbab000):
        return None
    s = cstr(va, 80)
    if len(s) >= 3 and all(32 <= c < 127 for c in s):
        return s.decode()
    # wide string
    w = rd(va, 80)
    if len(w) > 6 and w[1] == 0 and w[3] == 0 and 32 <= w[0] < 127:
        out = []
        for i in range(0, 80, 2):
            c = w[i]
            if w[i + 1] or not c:
                break
            out.append(chr(c))
        return "L" + "".join(out)
    return None


def find_str(s, wide=False):
    if isinstance(s, str):
        s = s.encode()
    if wide:
        s = s.decode().encode("utf-16le")
    return [m.start() + BASE for m in re.finditer(re.escape(s), IMG)]


def xrefs(va, lo=TEXT[0], hi=TEXT[1]):
    """VAs of code bytes equal to imm32 va (instruction start found by back-scan)."""
    pat = struct.pack("<I", va)
    out = []
    for m in re.finditer(re.escape(pat), IMG[lo - BASE: hi - BASE]):
        out.append(m.start() + lo)
    return out


def data_xrefs(va):
    return xrefs(va, BASE + 0x925000, BASE + 0xbab000)


def callers(f):
    out = []
    t = IMG[TEXT[0] - BASE: TEXT[1] - BASE]
    for op in (b"\xe8", b"\xe9"):
        i = 0
        while True:
            i = t.find(op, i)
            if i < 0 or i + 5 > len(t):
                break
            src = TEXT[0] + i
            if (src + 5 + struct.unpack_from("<i", t, i + 1)[0]) & 0xffffffff == f:
                out.append(src)
            i += 1
    return sorted(out)


def func_start(va, maxback=0x4000):
    """Heuristic: walk back to a byte after CC/90 padding (or a ret) that begins a sane prologue."""
    o = va - BASE
    for k in range(o, o - maxback, -1):
        if IMG[k - 1] in (0xCC,) and IMG[k] not in (0xCC,):
            return k + BASE
    return None


def ann(ins):
    out = []
    for m in re.finditer(r"0x[0-9a-f]+", ins.op_str):
        v = int(m.group(0), 16)
        if v in IMPORTS:
            out.append(IMPORTS[v])
        elif 0x925000 + BASE > v >= BASE:
            pass
        s = is_str(v) if v > 0x10000 else None
        if s:
            out.append(repr(s[:60]))
        elif v >= BASE + 0x925000 and v < BASE + 0xbab000 and v + 4 <= BASE + len(IMG):
            p = u32(v)
            if p in IMPORTS:
                out.append(IMPORTS[p])
    return ("  ; " + ", ".join(out)) if out else ""


def dis(va, n=30, stop_ret=False):
    lines = []
    code = rd(va, n * 15)
    for i, ins in enumerate(MD.disasm(code, va)):
        if i >= n:
            break
        lines.append("%08x  %s %s%s" % (ins.address, ins.mnemonic, ins.op_str, ann(ins)))
        if stop_ret and ins.mnemonic in ("ret", "retn") and IMG[ins.address + ins.size - BASE] == 0xCC:
            break
    return "\n".join(lines)


def insns(va, n=400, stop_ret=True):
    out = []
    for ins in MD.disasm(rd(va, n * 15), va):
        out.append(ins)
        if len(out) >= n:
            break
        if stop_ret and ins.mnemonic in ("ret", "retn") and IMG[ins.address + ins.size - BASE] == 0xCC:
            break
    return out


def calls_in(f, n=2000):
    """List (addr, target) of direct calls in function f."""
    r = []
    for ins in insns(f, n):
        if ins.mnemonic == "call":
            r.append((ins.address, ins.op_str))
    return r


if __name__ == "__main__":
    cmd = sys.argv[1]
    if cmd == "str":
        for a in find_str(sys.argv[2]):
            print("str %08x" % a, [("%08x" % x, "%08x" % (func_start(x) or 0)) for x in xrefs(a)][:20])
    elif cmd == "dis":
        print(dis(int(sys.argv[2], 16), int(sys.argv[3]) if len(sys.argv) > 3 else 30))
    elif cmd == "fn":
        f = func_start(int(sys.argv[2], 16))
        print("func %08x" % f)
        print(dis(f, int(sys.argv[3]) if len(sys.argv) > 3 else 400, stop_ret=True))
    elif cmd == "xref":
        v = int(sys.argv[2], 16)
        print("imm:", ["%08x" % x for x in xrefs(v)][:40])
        print("data:", ["%08x" % x for x in data_xrefs(v)][:40])
        print("call:", ["%08x" % x for x in callers(v)][:40])


def summ(f, n=600):
    """Compact view: only calls and pushes/movs of interesting immediates (strings/imports/globals)."""
    out = []
    for ins in insns(f, n):
        a = ann(ins)
        if ins.mnemonic in ("call", "jmp") and ins.op_str.startswith("0x") or a or ins.mnemonic.startswith("ret"):
            out.append("%x %s %s%s" % (ins.address, ins.mnemonic, ins.op_str, a))
    return "\n".join(out)
