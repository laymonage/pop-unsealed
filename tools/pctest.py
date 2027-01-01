"""Launch the PC game (optionally with DLC forges hard-linked in + a scimitar.ini) and poll live state.

Usage: python tools/pctest.py base|dll|dlc [SECONDS] [--gog|--ubisoft] [--src DIR] [--args "..."] [--quit] [--press "T:VK,.."] [--clicks "T:fx,fy;.."]
  --press: press a virtual key once at T seconds (0x1B = Escape opens the pause menu); --clicks: left-click once at T seconds at a fraction of the game's picture
  (pause menu: "Quit to main menu" = 0.5,0.71, its confirm dialog "Quit" = 0.43,0.575).
  Load the newest save through the real menu (Prince in control at ~32 s; a click before ~10 s is lost):
    UNSEALED_MANUAL_MENU=1 python tools/pctest.py dlc 60 --clicks "10:0.5,0.6;16:0.5,0.553;21.5:0.2,0.465;23.5:0.86,0.873" --shots "34,45"
  --shots "T,T": screenshots to out/pctest/shot_<T>.png.
  --shoton REGEX: 10 screenshots (out/pctest/on_<n>.png) from the moment the loader log matches.
  --burst REGEX: 24 quick screenshots (out/pctest/burst_<n>.png, one per ~0.12 s) from the moment the log matches.
  --mash TOK: while a struggle runs (log: "struggle start" .. "struggle end") send TOK over and over (e.g. "L*0.05") instead of
  the --combo tokens.  --mashall: all the time (within the --combo seconds), e.g. tapping "0x20*0.05" for the sprint clash.
  --combo "T0-T1:tok tok ..;T0-T1:..": between T0 and T1 seconds repeat the tokens, one per ~0.5 s loop: L/R/M = mouse button in place (no
  cursor move), a hex virtual key (0x45 = E), a+b = held together, a*S = hold S seconds, @X,Y = move the mouse (camera),
  - = wait.
  New Game -> King's cutscene -> duel without playing: tools/scenarios/king_fight.sh
    --until "AV at|DuelArenaEvent type [12]"   (winning the fight makes the game autosave into the real save folder;
    if the duel does not start, the first stop came before the end of the opening cutscene: shift all stops)
  With UNSEALED_MANUAL_MENU=1 (save loaded through the menu) UNSEALED_TEST_TELEPORT works in any area. UNSEALED_TEST_TRACKALL=1: track all
  spawners (duel.cpp), to test unloading.  
  --args: pass a real command line (as the Ubisoft launcher does).  --quit: at the end send WM_CLOSE and wait
  up to 30 s for a normal exit (exit code and any crash in the loader log show the shutdown path).
  --noini: dlc mode without scimitar.ini: the base game starts and the Epilogue is reached through "Bonus content" in the main menu.
  --ini "Section.Key=1,..": write a unsealed.ini with these settings for the run (Menu.EpilogueSaves=1).
  Runs with the loader are always windowed; --display fullscreen|borderless only to test those modes. They go on in the background unless --ini has
  Display.PauseInBackground=1 (full screen always stops there). "base" has no loader: the game's own mode.
  --docs DIR: the game uses DIR instead of the Documents folder (put a copy of "Documents\\Prince of Persia" in it), so a run that
  autosaves does not touch the real saves.
  Keys, clicks, and pictures go through the loader (src/core/testinput.cpp), so the game may stay behind other windows and never gets your input.
  --realinput: the real keyboard and mouse, the game must be in front ("base" and full screen always do this). Such a run, if it presses keys,
  clicks, or lasts more than 2 minutes, first opens a window: Enter there starts it, or 60 s without input; Esc or closing it cancels
  (--noidle: do not ask). Others start at once, and so does a run right after another one.
  --loadsave: with --ini "Menu.EpilogueSaves=1", load the newest save as soon as the list is there.  --comboafter REGEX: the times of
  --combo count from the moment the log matches.  --combowhile "TEXT~REGEX": press --combo only while the last log line with TEXT matches REGEX.
  --until REGEX: stop as soon as the loader log matches (give success and failure patterns: "loaded|AV at").
  base: plain launch.  dll: launch with the loader (out/build/pc/dinput8.dll) copied in.
  --gog: use the GOG install (live-state polling is Steam-only and skipped).  --ubisoft: the Ubisoft Connect
  install; Connect ends the game that we start and starts it again itself, the run goes on with that one. The game gets the
  test variables (--docs) from Connect, and Connect from us: so it must not run before, and is closed afterwards.  The loader log
  unsealed.log is copied to out/pctest/ and printed.  dlc: hard-links out/pc/DataPC_DLCWorld*.forge, DataPC_lod_dlc.forge and the
  DataPC_StreamedSounds*_dlc.forge into the
  game dir and writes scimitar.ini ([PC] COMMANDLINE=/world:DLCWorld + env PCTEST_EXTRA); the loader then
  starts the Epilogue by itself (no click needed); everything
  added is removed again afterwards.  Every 2 s prints the BigFile manager forge list (mgr=[0xf3335c],
  names at mgr+0xa0/+0xa4), class count, settings world/mission, and the exit code if the game dies.
  Only the PID it started is killed.  See notes/pc_engine_map.md.
"""
import atexit, ctypes as C, ctypes.wintypes as W, mmap, os, re, shutil, struct, subprocess, sys, tempfile, time, zlib
import games
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))  # this checkout (worktrees: own build + out/pctest)
GOG = "--gog" in sys.argv
UBISOFT = "--ubisoft" in sys.argv
STORE = "gog" if GOG else "ubisoft" if UBISOFT else "steam"
GAME = {"gog": games.GOG, "ubisoft": games.UBISOFT, "steam": games.STEAM}[STORE]
EXE = "PrinceOfPersia_Launcher.exe" if STORE == "steam" else "Prince of Persia.exe"
SRC = sys.argv[sys.argv.index("--src") + 1] if "--src" in sys.argv else os.path.join(ROOT, "out", "pc")
DLL = os.environ.get("PCTEST_DLL") or os.path.join(ROOT, "out", "build", "pc", "dinput8.dll")  # another build, to compare
ASI = os.environ.get("PCTEST_ASI")  # dinput8.dll of an ASI loader: ours is then installed as unsealed.asi
k32 = C.WinDLL("kernel32", use_last_error=True)
k32.OpenProcess.restype = W.HANDLE
k32.GetExitCodeProcess.argtypes = [W.HANDLE, C.POINTER(W.DWORD)]; k32.CloseHandle.argtypes = [W.HANDLE]
k32.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.POINTER(C.c_size_t)]
FILES = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge",
         "DataPC_StreamedSounds_dlc.forge"] + ["DataPC_StreamedSounds%s_dlc.forge" % l for l in ("Eng", "Fre", "Ger", "Ita", "Spa")] + ["EKShadersPC_dlc.bin"]
args = [a for a in sys.argv[1:] if not a.startswith("--")]
if "--keys" in sys.argv: args.remove(sys.argv[sys.argv.index("--keys") + 1])
if "--until" in sys.argv: args.remove(sys.argv[sys.argv.index("--until") + 1])
if "--click" in sys.argv:
    args.remove(sys.argv[sys.argv.index("--click") + 1]); args.remove(sys.argv[sys.argv.index("--click") + 2])
if "--src" in sys.argv: args.remove(SRC)
if "--docs" in sys.argv:
    v = sys.argv[sys.argv.index("--docs") + 1]; args.remove(v)
    os.environ["UNSEALED_TEST_DOCS"] = os.path.abspath(v); assert os.path.isdir(os.path.join(v, "Prince of Persia"))
SHOTS = []  # --shots "T,T,..": save the screen to out/pctest/shot_<T>.png at T seconds
if "--shots" in sys.argv:
    v = sys.argv[sys.argv.index("--shots") + 1]; args.remove(v)
    SHOTS = sorted(float(t) for t in v.split(","))
SHOTON = None  # --shoton "REGEX": once the loader log matches, 10 screenshots, one per ~0.7 s, to out/pctest/on_<n>.png
if "--shoton" in sys.argv:
    SHOTON = [sys.argv[sys.argv.index("--shoton") + 1], 0, 0.0]; args.remove(SHOTON[0])
BURST = None
if "--burst" in sys.argv: BURST = sys.argv[sys.argv.index("--burst") + 1]; args.remove(BURST)
PRESS = []  # --press "T:VK[,T:VK...]": press virtual key VK (hex ok) once at T seconds (e.g. 100:0x1B = Escape)
CLICKS = []  # --clicks "T:fx,fy[;T:fx,fy]": left-click once at T seconds at that fraction of the game's picture
if "--clicks" in sys.argv:
    v = sys.argv[sys.argv.index("--clicks") + 1]; args.remove(v)
    CLICKS = sorted((float(t), tuple(float(c) for c in xy.split(","))) for t, xy in (x.split(":") for x in v.split(";")))
if "--press" in sys.argv:
    v = sys.argv[sys.argv.index("--press") + 1]; args.remove(v)
    PRESS = sorted((float(t), int(k, 0)) for t, k in (x.split(":") for x in v.split(",")))
INI = ""
if "--ini" in sys.argv: INI = sys.argv[sys.argv.index("--ini") + 1]; args.remove(INI)
DISPLAY = "windowed"
if "--display" in sys.argv: DISPLAY = sys.argv[sys.argv.index("--display") + 1]; args.remove(DISPLAY)
INI = ",".join(["Display.DisplayMode=" + DISPLAY] + [d for d in ("Startup.SkipLogo=1", "Display.PauseInBackground=0") if d.split("=")[0] not in INI] + [x for x in INI.split(",") if x and not x.startswith("Display.DisplayMode=")])
LOAD = "--loadsave" in sys.argv; LOADAT = 0
COMBOAFTER = None
if "--comboafter" in sys.argv: COMBOAFTER = sys.argv[sys.argv.index("--comboafter") + 1]; args.remove(COMBOAFTER)
COMBOWHILE = None
if "--combowhile" in sys.argv: COMBOWHILE = sys.argv[sys.argv.index("--combowhile") + 1].split("~"); args.remove("~".join(COMBOWHILE))
MASH = None
if "--mash" in sys.argv: MASH = sys.argv[sys.argv.index("--mash") + 1]; args.remove(MASH)
COMBOS = []; COMBO = None  # --combo "T0-T1:tok tok;T0-T1:tok"
if "--combo" in sys.argv:
    v = sys.argv[sys.argv.index("--combo") + 1]; args.remove(v)
    for x in v.split(";"):
        r, toks = x.split(":", 1); toks = toks.split(); COMBOS.append([float(t) for t in r.split("-")] + [toks, 0])
        for t in toks: assert re.fullmatch(r"-|@-?\d+,-?\d+|([LRM]|0x[0-9A-Fa-f]+)(\+([LRM]|0x[0-9A-Fa-f]+))*(\*[\d.]+)?", t), "--combo: " + t
    COMBOS.sort(key=lambda c: c[0]); COMBO = COMBOS[0]
if "--world" in sys.argv: args.remove(sys.argv[sys.argv.index("--world") + 1])
PRESSED, CLICKED = bool(PRESS), bool(CLICKS)
mode = args[0]  # base | dll | dlc
INJECT = mode != "base" and DISPLAY != "fullscreen" and "--realinput" not in sys.argv
if INJECT:  # shared with src/core/testinput.cpp: 256 keys, 8 mouse buttons, sum of the mouse's movements x, y, pictures wanted and done, 960 x 540 pixels
    PAD = mmap.mmap(-1, 280 + 960 * 540 * 4, tagname="unsealed_input_%d" % os.getpid()); os.environ["UNSEALED_TEST_INPUT"] = "unsealed_input_%d" % os.getpid()
WAIT = int(args[1]) if len(args) > 1 else 30


def key(vk, down):
    if INJECT: PAD[vk] = down; return
    u = C.windll.user32; ex = 1 if 0x21 <= vk <= 0x2E else 0  # extended-key flag for arrows/nav keys
    u.keybd_event(vk, u.MapVirtualKeyW(vk, 0), ex | (0 if down else 2), 0)


def button(k, down):
    if INJECT: PAD[256 + "LRM".index(k)] = down
    else: C.windll.user32.mouse_event({"L": 2, "R": 8, "M": 0x20}[k] << (not down), 0, 0, 0, 0)


def move(dx, dy):
    """Move the mouse as for turning the camera"""
    if not INJECT: C.windll.user32.mouse_event(1, dx, dy, 0, 0); return
    x, y = struct.unpack_from("<ii", PAD, 264); struct.pack_into("<ii", PAD, 264, x + dx, y + dy)


def click(fx, fy):
    move_cursor(fx, fy); time.sleep(0.3); button("L", 1); time.sleep(0.1); button("L", 0)


def send(tok):
    if tok == "-": return
    if tok.startswith("@"): move(*(int(v) for v in tok[1:].split(","))); return
    tok, _, hold = tok.partition("*")
    keys = tok.split("+")
    for down in (1, 0):
        for k in keys:
            if k in "LRM": button(k, down)
            else: key(int(k, 0), down)
        if down: time.sleep(float(hold or 0.12))


class Restarted:
    """The game that Ubisoft Connect started in place of ours; what this script needs of Popen"""
    def __init__(self, pid):
        self.pid, self.returncode = pid, None
        self.h = k32.OpenProcess(0x1F0FFF, False, pid)
        if not self.h: raise OSError("game %d cannot be opened: error %d" % (pid, C.get_last_error()))
    def poll(self):
        code = W.DWORD()
        if self.returncode is None and k32.WaitForSingleObject(W.HANDLE(self.h), 0) == 0:
            k32.GetExitCodeProcess(self.h, C.byref(code)); self.returncode = code.value
        return self.returncode
    def wait(self, timeout=None):
        end = time.time() + (timeout or 1e9)
        while self.poll() is None:
            if time.time() > end: raise subprocess.TimeoutExpired(EXE, timeout)
            time.sleep(0.1)
        return self.returncode
    def kill(self): k32.TerminateProcess(W.HANDLE(self.h), 1)


def running(exe):
    """Process ids of the program with this path (other stores have an exe of the same name)"""
    pids = (W.DWORD * 4096)(); n = W.DWORD(); out = set()
    C.windll.psapi.EnumProcesses(pids, C.sizeof(pids), C.byref(n))
    for pid in pids[:n.value // 4]:
        h = k32.OpenProcess(0x1000, False, pid)
        if not h: continue
        name = C.create_unicode_buffer(1024); size = W.DWORD(1024)
        if k32.QueryFullProcessImageNameW(W.HANDLE(h), 0, name, C.byref(size)) and os.path.normcase(name.value) == os.path.normcase(exe): out.add(pid)
        k32.CloseHandle(h)
    return out


def connect_exe():
    return os.path.join(games._reg("HKEY_LOCAL_MACHINE", r"SOFTWARE\Ubisoft\Launcher", "InstallDir") or "", "upc.exe")


def close_connect():
    """The Connect that this run started: it would hand the test variables to the next game, which then saves into the test's folder."""
    for pid in running(connect_exe()): subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True)
    print("Ubisoft Connect closed, still running:", running(connect_exe()) or "none")


def follow_connect(p, limit=90):
    """uplay32.dll ends a game that Connect did not start (exit before the loader runs), and Connect starts it again."""
    old, end = p.pid, time.time() + limit
    while time.time() < end:
        if p.poll() is not None:
            for pid in running(os.path.join(GAME, EXE)) - {old}: print("restarted by Ubisoft Connect"); return Restarted(pid)
        elif os.path.exists(LOG) and "cmdline:" in open(LOG, errors="replace").read(): return p  # it runs without a restart
        time.sleep(0.2)
    print("Ubisoft Connect did not start the game within %d s" % limit)
    return p


def game_window():
    """The game's visible window, or None"""
    u = C.windll.user32; pid = W.DWORD(); found = []; name = C.create_unicode_buffer(32)
    def look(hw, _):
        u.GetWindowThreadProcessId(W.HWND(hw), C.byref(pid))
        if pid.value == p.pid and u.IsWindowVisible(W.HWND(hw)) and u.GetClassNameW(W.HWND(hw), name, 32) and name.value == "PrinceOfPersia": found.append(hw)
        return True
    u.EnumWindows(C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)(look), 0)
    return found[0] if found else None


def in_front():
    """The game window has the focus (else input and screenshots would hit the user's desktop). With injected input it is enough that it is there."""
    return game_window() is not None if INJECT else focused()


def focused():
    u = C.windll.user32; pid = W.DWORD()
    u.GetForegroundWindow.restype = W.HWND
    u.GetWindowThreadProcessId(W.HWND(u.GetForegroundWindow()), C.byref(pid))
    return pid.value == p.pid


def game_rect():
    """Client area (x, y, w, h) of the window in front, on the screen; call only while in_front()."""
    u = C.windll.user32; u.SetProcessDPIAware(); u.GetForegroundWindow.restype = W.HWND
    hw = W.HWND(u.GetForegroundWindow()); r = W.RECT(); o = W.POINT(0, 0)
    u.GetClientRect(hw, C.byref(r)); u.ClientToScreen(hw, C.byref(o))
    return o.x, o.y, r.right, r.bottom


def move_cursor(fx, fy):
    if INJECT:  # the pointer of the game's menu; 0x5553: see testinput.cpp
        u = C.windll.user32; hw = W.HWND(game_window()); r = W.RECT(); u.GetClientRect(hw, C.byref(r))
        u.PostMessageW(hw, 0x200, 0x5553, int(r.right * fx) | int(r.bottom * fy) << 16); return
    x, y, w, h = game_rect(); C.windll.user32.SetCursorPos(int(x + w * fx), int(y + h * fy))


def struggling():
    try: t = open(LOG, errors="replace").read()
    except OSError: return False
    return t.rfind("struggle start") > t.rfind("struggle end")


def screenshot(path):
    """Save the game's picture, but only while the game is in front: anything else on it is the user's."""
    raw = grab() if in_front() else None
    if raw is None or not in_front():
        print("no screenshot, the game %s:" % ("draws nothing" if INJECT else "is not in front"), os.path.basename(path)); return
    os.makedirs(os.path.dirname(path), exist_ok=True); save_png(path, raw)


def wait_idle():
    """The game takes the screen: tools/idle_prompt.py asks in a window of its own, and goes on by itself once nobody has used the computer for a
    minute. Not asked again when this run follows another and nothing was touched since: the last input was then the test's own."""
    class LII(C.Structure): _fields_ = [("n", C.c_uint), ("t", C.c_uint)]
    li = LII(8); C.windll.user32.GetLastInputInfo(C.byref(li)); now = C.windll.kernel32.GetTickCount() & 0xffffffff
    try: end = int(open(RUN_END).read())
    except (OSError, ValueError): end = None
    if end is not None and 0 <= now - end < 60000 and li.t <= end: return
    if os.path.exists(GO): os.remove(GO)
    w = subprocess.Popen(["conhost.exe", sys.executable, os.path.join(ROOT, "tools", "idle_prompt.py"), GO, os.environ.get("NAME") or " ".join(sys.argv[1:4])],
                         creationflags=subprocess.CREATE_NEW_CONSOLE)
    while not os.path.exists(GO):
        if w.poll() is not None and not os.path.exists(GO): sys.exit("NOT RUN: cancelled in the window, or the computer was in use")
        time.sleep(0.1)


def grab(w=960, h=540):
    """The game's picture scaled to w x h, as bottom-up BGRX bytes (a few ms), or None."""
    if INJECT:  # the game copies its next frame, also while its window is covered
        n = struct.unpack_from("<i", PAD, 272)[0] + 1; struct.pack_into("<i", PAD, 272, n); end = time.time() + 3
        while struct.unpack_from("<i", PAD, 276)[0] != n:
            if time.time() > end or p.poll() is not None: return None
            time.sleep(0.005)
        return b"".join(PAD[280 + y * 3840:280 + y * 3840 + 3840] for y in range(539, -1, -1))
    u, g = C.windll.user32, C.windll.gdi32
    for f in (u.GetDC, g.CreateCompatibleDC, g.CreateCompatibleBitmap, g.SelectObject): f.restype = C.c_void_p
    dc = C.c_void_p(u.GetDC(None)); m = C.c_void_p(g.CreateCompatibleDC(dc))
    gx, gy, gw, gh = game_rect()
    bmp = C.c_void_p(g.CreateCompatibleBitmap(dc, w, h)); old = C.c_void_p(g.SelectObject(m, bmp))
    g.SetStretchBltMode(m, 3)
    g.StretchBlt(m, 0, 0, w, h, dc, gx, gy, gw, gh, 0xCC0020)
    g.SelectObject(m, old); buf = C.create_string_buffer(w * h * 4)
    g.GetDIBits(dc, bmp, 0, h, buf, C.create_string_buffer(struct.pack("<IiiHHIIiiII", 40, w, h, 1, 32, 0, 0, 0, 0, 0, 0) + bytes(16)), 0)
    g.DeleteObject(bmp); g.DeleteDC(m); u.ReleaseDC(None, dc)
    return buf.raw


def save_png(path, raw, w=960, h=540):
    rows = bytearray()
    for y in range(h - 1, -1, -1):
        r = raw[y * w * 4:(y + 1) * w * 4]; o = bytearray(w * 3); o[0::3] = r[2::4]; o[1::3] = r[1::4]; o[2::3] = r[0::4]
        rows += b"\0" + o
    chunk = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
    open(path, "wb").write(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0)) +
                           chunk(b"IDAT", zlib.compress(bytes(rows), 1)) + chunk(b"IEND", b""))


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
    wm = u32(h, 0xf0e868)
    if wm:
        arr = u32(h, wm + 0x1c); cnt = (u32(h, wm + 0x20) or 0) & 0x3fff
        out["worlds"] = [(cstr(h, u32(h, arr + 8 * i)), hex(u32(h, arr + 8 * i + 4))) for i in range(min(cnt, 32))]
    s = u32(h, 0xf0e824)
    if s:
        out["world0"] = cstr(h, s + 0x79c); out["nworld"] = u32(h, s + 0x798)
        out["mission"] = cstr(h, s + 0x450e)
    return out


class CONTEXT32(C.Structure):  # WOW64_CONTEXT (x86)
    _fields_ = [("ContextFlags", W.DWORD), ("Dr", W.DWORD * 6), ("FloatSave", C.c_byte * 112),
                ("Seg", W.DWORD * 4), ("Edi", W.DWORD), ("Esi", W.DWORD), ("Ebx", W.DWORD), ("Edx", W.DWORD),
                ("Ecx", W.DWORD), ("Eax", W.DWORD), ("Ebp", W.DWORD), ("Eip", W.DWORD), ("SegCs", W.DWORD),
                ("EFlags", W.DWORD), ("Esp", W.DWORD), ("SegSs", W.DWORD), ("Ext", C.c_byte * 512)]


def dump_stacks(h, pid):
    """Per thread: eip and the exe-range dwords on the top of the stack (likely return addresses)."""
    class TE(C.Structure):
        _fields_ = [("dwSize", W.DWORD), ("cntUsage", W.DWORD), ("th32ThreadID", W.DWORD),
                    ("th32OwnerProcessID", W.DWORD), ("tpBasePri", W.LONG), ("tpDeltaPri", W.LONG), ("dwFlags", W.DWORD)]
    k32.CreateToolhelp32Snapshot.restype = W.HANDLE
    k32.OpenThread.restype = W.HANDLE
    snap = k32.CreateToolhelp32Snapshot(4, 0)
    te = TE(); te.dwSize = C.sizeof(TE)
    ok = k32.Thread32First(snap, C.byref(te))
    while ok:
        if te.th32OwnerProcessID == pid:
            th = k32.OpenThread(0x1FFFFF, False, te.th32ThreadID)
            k32.Wow64SuspendThread(th)
            ctx = CONTEXT32(); ctx.ContextFlags = 0x10007
            if k32.Wow64GetThreadContext(th, C.byref(ctx)):
                stk = rpm(h, ctx.Esp, 0x400) or b""
                rets = [v for v in struct.unpack("<%dI" % (len(stk) // 4), stk) if 0x401000 <= v < 0xd30000][:14]
                print("tid %5d eip %08x  %s" % (te.th32ThreadID, ctx.Eip, " ".join("%x" % v for v in rets)))
            k32.ResumeThread(th); k32.CloseHandle(th)
        ok = k32.Thread32Next(snap, C.byref(te))
    k32.CloseHandle(snap)


# One game run at a time across all checkouts/agents (single screen, mouse and game folder).
LOCK = os.path.join(tempfile.gettempdir(), "unsealed_game.lock")
GO, RUN_END = LOCK + ".go", LOCK + ".end"  # answer of the window; tick count when the last run ended


def pid_alive(pid):
    x = k32.OpenProcess(0x1000, False, pid)
    if not x: return False
    code = W.DWORD(); k32.GetExitCodeProcess(x, C.byref(code)); k32.CloseHandle(x)
    return code.value == 259


def take_lock(limit=900):
    t = time.time()
    while True:
        try:
            fd = os.open(LOCK, os.O_CREAT | os.O_EXCL | os.O_WRONLY); os.write(fd, str(os.getpid()).encode()); os.close(fd); return
        except FileExistsError:
            try: pid = int(open(LOCK).read() or 0)
            except (OSError, ValueError): pid = 0
            if pid and not pid_alive(pid):
                try: os.remove(LOCK)
                except OSError: pass
                continue
            if time.time() - t > limit: sys.exit("game lock held by pid %d" % pid)
            time.sleep(1)


take_lock()
# Runs that use the real keyboard or mouse, or take the focus for long, wait until the user is away; the others start at once.
if not INJECT and "--noidle" not in sys.argv and (PRESS or LOAD or CLICKS or COMBO or MASH or "--keys" in sys.argv or "--click" in sys.argv or WAIT > 120): wait_idle()
atexit.register(lambda: [os.remove(f) for f in (GO, LOCK) if os.path.exists(f)])
added = []; p = None
LOGDIR = os.path.join(GAME, "unsealed", "logs")  # logs + crash dumps (moved to out/pctest/ afterwards)
LOG = os.path.join(LOGDIR, "unsealed.log")
assert not os.path.exists(LOGDIR), LOGDIR
if UBISOFT and running(connect_exe()): sys.exit("NOT RUN: exit Ubisoft Connect first, else the game does not get the test variables (--docs)")
try:
    if mode in ("dll", "dlc"):
        dst = os.path.join(GAME, "dinput8.dll")
        assert not os.path.exists(dst)
        if ASI:  # the loader of other mods takes the name, ours is loaded by it
            shutil.copyfile(ASI, dst); added.append(dst)
            dst = os.path.join(GAME, "unsealed.asi")
            assert not os.path.exists(dst)
        shutil.copyfile(DLL, dst); added.append(dst)
    if mode == "dlc":
        for f in FILES:
            dst = os.path.join(GAME, f)
            assert not os.path.exists(dst)
            os.link(os.path.join(SRC, f), dst); added.append(dst)
    if mode != "base":
        dst = os.path.join(GAME, "unsealed.ini"); assert not os.path.exists(dst)
        sections = {}  # each section once: Windows reads only the first one of a name
        for x in INI.split(","): s, kv = x.split(".", 1); sections.setdefault(s, []).append(kv)
        open(dst, "w").write("".join("[%s]\n%s\n" % (s, "\n".join(kv)) for s, kv in sections.items())); added.append(dst)
    if mode == "dlc" and "--noini" not in sys.argv:
        ini = os.path.join(GAME, "scimitar.ini")
        assert not os.path.exists(ini)
        open(ini, "w").write("[PC]\nCOMMANDLINE=/world:%s %s\n" % (sys.argv[sys.argv.index("--world") + 1] if "--world" in sys.argv else "DLCWorld", os.environ.get("PCTEST_EXTRA", ""))); added.append(ini)
    env = dict(os.environ, SteamAppId="19980", SteamGameId="19980")
    # --args "..." : start with a real command line (the Ubisoft launcher does; the game then skips scimitar.ini)
    extra = sys.argv[sys.argv.index("--args") + 1].split() if "--args" in sys.argv else []
    p = subprocess.Popen([os.path.join(GAME, EXE)] + extra, cwd=GAME, env=env)
    if UBISOFT: p = follow_connect(p)
    print("pid", p.pid)
    if os.path.exists(GO): open(GO, "a").write(" %d" % p.pid)  # the window puts the game in front
    h = k32.OpenProcess(0x1F0FFF, False, p.pid)
    t0 = tf = time.time(); last = None; away = 0; sent = None; front = 0
    while time.time() - t0 < WAIT:
        if COMBO: COMBO = ([c for c in COMBOS if c[0] < time.time() - t0] or COMBOS)[-1 if time.time() - t0 > COMBOS[0][0] else 0]
        mashing = MASH and COMBO and time.time() - t0 > COMBO[0] and ("--mashall" in sys.argv or struggling())
        time.sleep(0.05 if mashing or BURST else 0.3 if COMBO else 0.5 if SHOTS or CLICKS or PRESS else 2)
        if not in_front() and tf - t0 > 12: away += time.time() - tf  # the window needs a moment to open
        if INJECT and focused(): front += time.time() - tf
        tf = time.time()
        if (LOAD or COMBOAFTER) and in_front() and os.path.exists(LOG):
            text = open(LOG, errors="replace").read()
            if LOAD and "loading screen:" in text: LOAD = False
            elif LOAD and "shortcut to the Epilogue's saves" in text and time.time() - LOADAT > 1.5:
                LOADAT = time.time(); print("%.1fs press Enter to load" % (time.time() - t0)); key(0x0D, 1); time.sleep(0.15); key(0x0D, 0)
            if COMBOAFTER and re.search(COMBOAFTER, text):
                COMBOAFTER = None
                for c in COMBOS: c[0] += time.time() - t0; c[1] += time.time() - t0
        if COMBO and not COMBOAFTER and COMBO[0] < time.time() - t0 < COMBO[1]:
            if in_front() and (not COMBOWHILE or re.search(COMBOWHILE[1], ([l for l in open(LOG, errors="replace") if COMBOWHILE[0] in l] or [""])[-1])):
                tok = MASH if mashing else COMBO[2][COMBO[3] % len(COMBO[2])]
                if tok != sent: print("combo %s from [%d]" % (tok, k32.GetTickCount() & 0xffffffff)); sent = tok  # the log's clock
                send(tok)
            COMBO[3] += 1
        if BURST and in_front() and os.path.exists(LOG) and re.search(BURST, open(LOG, errors="replace").read()):
            BURST = None; frames = []; tb = time.time()
            for n in range(24):
                im = grab()
                if im: frames.append((time.time() - tb, im))
                time.sleep(max(0, tb + 0.12 * (n + 1) - time.time()))
            for n, (dt, im) in enumerate(frames):
                save_png(os.path.join(ROOT, "out", "pctest", "burst_%02d.png" % n), im)
            print("%.1fs burst, frames at %s" % (tb - t0, " ".join("%.2f" % f[0] for f in frames)))
        if SHOTON and SHOTON[1] < 10 and in_front() and time.time() - SHOTON[2] > 0.7:
            if SHOTON[1] or (os.path.exists(LOG) and re.search(SHOTON[0], open(LOG, errors="replace").read())):
                SHOTON[1] += 1; SHOTON[2] = time.time()
                screenshot(os.path.join(ROOT, "out", "pctest", "on_%d.png" % SHOTON[1])); print("%.1fs shot on_%d" % (time.time() - t0, SHOTON[1]))
        while SHOTS and time.time() - t0 > SHOTS[0]:
            t = SHOTS.pop(0); screenshot(os.path.join(ROOT, "out", "pctest", "shot_%g.png" % t)); print("shot", t)
        if p.poll() is not None:
            print("EXITED after %.1fs code 0x%08x" % (time.time() - t0, p.returncode & 0xffffffff)); break
        while CLICKS and time.time() - t0 > CLICKS[0][0] and in_front():
            fx, fy = CLICKS.pop(0)[1]; print("%.0fs click %s,%s" % (time.time() - t0, fx, fy))
            click(fx, fy)
        while PRESS and time.time() - t0 > PRESS[0][0] and in_front():  # never into another window
            vk = PRESS.pop(0)[1]; print("%.0fs press vk 0x%x" % (time.time() - t0, vk))
            key(vk, 1); time.sleep(0.15); key(vk, 0)
        if "--keys" in sys.argv and in_front() and time.time() - t0 > int(sys.argv[sys.argv.index("--keys") + 1]):
            for vk in (0x0D, 0x20): key(vk, 1); time.sleep(0.1); key(vk, 0)  # Enter, Space
        if "--until" in sys.argv:
            try:
                if re.search(sys.argv[sys.argv.index("--until") + 1], open(LOG, errors="replace").read()):
                    print("--until matched, stopping"); break
            except OSError:
                pass
        if "--click" in sys.argv and in_front() and time.time() - t0 > int(sys.argv[sys.argv.index("--click") + 1]):
            fx, fy = [float(v) for v in sys.argv[sys.argv.index("--click") + 2].split(",")]
            click(fx, fy)
        if STORE != "steam":
            continue
        try:
            s = snapshot(h)
            if s != last:
                print("%.0fs" % (time.time() - t0), s); last = s
        except Exception as e:
            print("snap err", e)
    if not away: open(RUN_END, "w").write(str(C.windll.kernel32.GetTickCount() & 0xffffffff))
    elif os.path.exists(RUN_END): os.remove(RUN_END)
    if INJECT and (PRESSED or CLICKED or COMBOS) and "test input: the game reads" not in (open(LOG, errors="replace").read() if os.path.exists(LOG) else ""):
        print("FOCUS: the game did not read the runner's keys and mouse (a build without core/testinput.cpp needs --realinput)")
    if front: print("FOCUS: the game was in front for %.0f s, although it does not need to" % front)
    if away: print("FOCUS: the game was not in front for %.0f s, presses and screenshots were left out" % away)
    if p.poll() is None:
        if "--shot" in sys.argv:
            shot = os.path.join(ROOT, "out", "pctest", STORE + "_" + mode + ".png")
            screenshot(shot)
        if "--stacks" in sys.argv:
            dump_stacks(h, p.pid)
        if "--quit" in sys.argv:  # close the window like the user does and watch the shutdown path
            u = C.windll.user32
            wins = []
            cb = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)(lambda hw, _: (wins.append(hw) if u.GetWindowThreadProcessId(hw, C.byref(pid_)) and pid_.value == p.pid and u.IsWindowVisible(hw) else None) or True)
            pid_ = W.DWORD()
            u.EnumWindows(cb, 0)
            print("--quit: WM_CLOSE to", ["%x" % (w or 0) for w in wins])
            for w in wins: u.PostMessageW(w, 0x10, 0, 0)
            try:
                p.wait(30); print("QUIT: exited, code 0x%08x" % (p.returncode & 0xffffffff))
            except subprocess.TimeoutExpired:
                print("QUIT: still running 30 s after WM_CLOSE")
        if p.poll() is None:
            print("alive at end; killing", p.pid)
            p.kill(); p.wait()
finally:
    if p and p.poll() is None: print("stopping the game after an error"); p.kill(); p.wait()
    if UBISOFT: close_connect()
    if os.path.exists(LOG):
        os.makedirs(os.path.join(ROOT, "out", "pctest"), exist_ok=True)
        keep = os.path.join(ROOT, "out", "pctest", STORE + "_" + mode + ".log")
        time.sleep(1)
        shutil.copyfile(LOG, keep)
        print("---- loader log (" + keep + ")"); print(open(keep, errors="replace").read()[-6000:])
    if os.path.isdir(LOGDIR):
        keep = os.path.join(ROOT, "out", "pctest", "unsealed_logs_" + time.strftime("%Y%m%d_%H%M%S"))
        shutil.move(LOGDIR, keep)
        print("unsealed\\logs ->", keep, os.listdir(keep))
        if not os.listdir(os.path.dirname(LOGDIR)): os.rmdir(os.path.dirname(LOGDIR))
    for f in added:
        for _ in range(10):
            try:
                if os.path.exists(f): os.remove(f)
                break
            except PermissionError:
                time.sleep(1)
    print("removed", added, "leftover:", [f for f in added if os.path.exists(f)])
