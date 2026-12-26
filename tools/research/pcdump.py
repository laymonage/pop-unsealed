"""Dump the decrypted PC game image from memory (SteamStub encrypts .text on disk).

Usage: python tools/research/pcdump.py [--wait SECONDS] OUT.exe

Starts PrinceOfPersia_Launcher.exe, waits for the stub to decrypt and jump to the
game, reads the whole image with ReadProcessMemory, kills the process and writes a
PE whose raw layout equals the virtual layout (FileAlignment = SectionAlignment,
PointerToRawData = VirtualAddress), so file offset == RVA.  Imports stay resolved
(IAT holds live addresses); OUT.imports.json maps IAT slots to module!export.
"""
import ctypes as C, ctypes.wintypes as W, json, os, struct, subprocess, sys, time
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))  # tools/
import games

GAME = games.STEAM
EXE = "PrinceOfPersia_Launcher.exe"
k32 = C.WinDLL("kernel32", use_last_error=True)
psapi = C.WinDLL("psapi", use_last_error=True)
PROCESS_ALL = 0x1F0FFF
k32.OpenProcess.restype = W.HANDLE
k32.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t)]
psapi.EnumProcessModulesEx.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.POINTER(W.DWORD), W.DWORD]
psapi.GetModuleFileNameExW.argtypes = [W.HANDLE, C.c_void_p, C.c_wchar_p, W.DWORD]


def read(h, addr, n):
    buf = C.create_string_buffer(n)
    got = C.c_size_t()
    out = bytearray(n)
    # read page by page so unreadable pages don't fail the whole read
    for off in range(0, n, 0x1000):
        m = min(0x1000, n - off)
        if k32.ReadProcessMemory(h, C.c_void_p(addr + off), buf, m, C.byref(got)):
            out[off:off + m] = buf.raw[:m]
    return bytes(out)


def modules(h):
    arr = (C.c_void_p * 1024)()
    need = W.DWORD()
    psapi.EnumProcessModulesEx(h, arr, C.sizeof(arr), C.byref(need), 3)
    res = []
    for i in range(need.value // C.sizeof(C.c_void_p)):
        name = C.create_unicode_buffer(260)
        psapi.GetModuleFileNameExW(h, arr[i], name, 260)
        res.append((arr[i], name.value))
    return res


def exports(h, base):
    hdr = read(h, base, 0x1000)
    pe = struct.unpack_from("<I", hdr, 0x3C)[0]
    rva, size = struct.unpack_from("<II", hdr, pe + 0x78)
    if not rva:
        return {}
    ed = read(h, base + rva, 40)
    nfun, nnames, afun, anames, aord = struct.unpack_from("<IIIII", ed, 20)
    if nfun > 20000 or nnames > 20000:
        return {}
    funcs = struct.unpack(f"<{nfun}I", read(h, base + afun, 4 * nfun))
    names = struct.unpack(f"<{nnames}I", read(h, base + anames, 4 * nnames))
    ords = struct.unpack(f"<{nnames}H", read(h, base + aord, 2 * nnames))
    base_ord = struct.unpack_from("<I", ed, 16)[0]
    out = {}
    for i, f in enumerate(funcs):
        out[base + f] = f"#{base_ord + i}"
    for n, o in zip(names, ords):
        s = read(h, base + n, 128).split(b"\0")[0].decode("latin1")
        out[base + funcs[o]] = s
    return out


def main():
    args = sys.argv[1:]
    wait = 15.0
    if args[0] == "--wait":
        wait = float(args[1]); args = args[2:]
    out = args[0]
    env = dict(os.environ, SteamAppId="19980", SteamGameId="19980")
    p = subprocess.Popen([os.path.join(GAME, EXE)], cwd=GAME, env=env)
    time.sleep(wait)
    h = k32.OpenProcess(PROCESS_ALL, False, p.pid)
    mods = modules(h)
    base = [b for b, n in mods if n.lower().endswith(EXE.lower())][0]
    hdr = read(h, base, 0x1000)
    pe = struct.unpack_from("<I", hdr, 0x3C)[0]
    opt = pe + 24
    size = struct.unpack_from("<I", hdr, opt + 56)[0]
    img = bytearray(read(h, base, size))
    open(out, "wb").write(img)
    expmap = {}
    for b, n in mods:
        if b != base:
            try:
                for a, s in exports(h, b).items():
                    expmap[a] = os.path.basename(n) + "!" + s
            except Exception:
                pass
    p.kill()
    # fix headers: raw == virtual
    nsec = struct.unpack_from("<H", img, pe + 6)[0]
    salign = struct.unpack_from("<I", img, opt + 32)[0]
    struct.pack_into("<I", img, opt + 36, salign)
    so = opt + struct.unpack_from("<H", img, pe + 20)[0]
    for i in range(nsec):
        o = so + 40 * i
        vs, va = struct.unpack_from("<II", img, o + 8)
        vs = (vs + salign - 1) & ~(salign - 1)
        struct.pack_into("<IIII", img, o + 8, vs, va, vs, va)
    # imports: scan .rdata for pointers into other modules
    imps = {}
    for off in range(0, len(img) - 4, 4):
        v = struct.unpack_from("<I", img, off)[0]
        if v in expmap:
            imps[hex(0x400000 + off)] = expmap[v]
    open(out, "wb").write(img)
    json.dump({"runtime_base": hex(base), "imports": imps}, open(out + ".imports.json", "w"), indent=0)
    print("base", hex(base), "size", hex(size), "import slots", len(imps))


if __name__ == "__main__":
    main()
