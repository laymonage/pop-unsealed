"""Launch the PC game (optionally with DLC forges hard-linked in + a scimitar.ini) and poll live state.

Usage: python tools/pctest.py base|dlc [SECONDS]
  base: plain launch.  dlc: hard-links out/pc/DataPC_DLCWorld*.forge + DataPC_lod_dlc.forge into the
  game dir and writes scimitar.ini ([PC] COMMANDLINE=/world:DLCWorld /mission:DLC_Root); everything
  added is removed again afterwards.  Every 2 s prints the BigFile manager forge list (mgr=[0xf3335c],
  names at mgr+0xa0/+0xa4), class count, settings world/mission, and the exit code if the game dies.
  Only the PID it started is killed.  See notes/pc_engine_map.md.
"""
import ctypes as C, ctypes.wintypes as W, os, struct, subprocess, sys, time
GAME = r"D:\Games\Steam\steamapps\common\Prince of Persia"
SRC = r"D:\Games\Modding\pop\repop\out\pc"
EXE = "PrinceOfPersia_Launcher.exe"
k32 = C.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.restype = W.HANDLE
k32.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t)]
FILES = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge"]
mode = sys.argv[1]  # base | dlc
WAIT = int(sys.argv[2]) if len(sys.argv) > 2 else 30


def rpm(h, a, n):
    b = C.create_string_buffer(n); got = C.c_size_t()
    if not k32.ReadProcessMemory(h, a, b, n, C.byref(got)):
        return None
    return b.raw


def u32(h, a):
    b = rpm(h, a, 4)
    return struct.unpack("<I", b)[0] if b else None


def cstr(h, a):
    b = rpm(h, a, 96)
    return b.split(b"\0")[0].decode("latin1") if b else None


def snapshot(h):
    out = {}
    mgr = u32(h, 0xf3335c); out["mgr"] = hex(mgr or 0)
    if mgr:
        arr = u32(h, mgr + 0xa0); cnt = (u32(h, mgr + 0xa4) or 0) & 0x3fff
        names = []
        for i in range(min(cnt, 64)):
            e = u32(h, arr + 4 * i)
            names.append(cstr(h, u32(h, e)) if e else None)
        out["forges"] = names
    out["classcount"] = (u32(h, 0xe4838c) or 0) & 0x3fff
    out["mainforge"] = hex(u32(h, 0xe46938) or 0)
    s = u32(h, 0xf0e824)
    if s:
        out["world0"] = cstr(h, s + 0x79c); out["nworld"] = u32(h, s + 0x798)
        out["mission"] = cstr(h, s + 0x450e)
    return out


added = []
try:
    if mode == "dlc":
        for f in FILES:
            dst = os.path.join(GAME, f)
            assert not os.path.exists(dst)
            os.link(os.path.join(SRC, f), dst); added.append(dst)
        ini = os.path.join(GAME, "scimitar.ini")
        assert not os.path.exists(ini)
        open(ini, "w").write("[PC]\nCOMMANDLINE=/world:DLCWorld /mission:DLC_Root\n"); added.append(ini)
    env = dict(os.environ, SteamAppId="19980", SteamGameId="19980")
    p = subprocess.Popen([os.path.join(GAME, EXE)], cwd=GAME, env=env)
    print("pid", p.pid)
    h = k32.OpenProcess(0x1F0FFF, False, p.pid)
    t0 = time.time(); last = None
    while time.time() - t0 < WAIT:
        time.sleep(2)
        if p.poll() is not None:
            print("EXITED after %.1fs code 0x%08x" % (time.time() - t0, p.returncode & 0xffffffff)); break
        try:
            s = snapshot(h)
            if s != last:
                print("%.0fs" % (time.time() - t0), s); last = s
        except Exception as e:
            print("snap err", e)
    if p.poll() is None:
        print("alive at end; killing", p.pid)
        p.kill(); p.wait()
finally:
    for f in added:
        for _ in range(10):
            try:
                os.remove(f); break
            except PermissionError:
                time.sleep(1)
    print("removed", added, "leftover:", [f for f in added if os.path.exists(f)])
