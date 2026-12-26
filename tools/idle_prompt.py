"""The window that pctest.py opens before a run that needs the keyboard, the mouse or the screen for long.

Usage: python tools/idle_prompt.py FILE NAME [SECS] [LIMIT]   (started by pctest.py in a console of its own)
Goes on when Enter is pressed in it, or when mouse and keyboard were not touched for SECS (60). Closed, Esc, or LIMIT (300 s) over: not run.
Says "go" by writing it to FILE. pctest.py then adds the game's process id, and this window, which may do so after the key press, puts
the game in front before it closes.
"""
import ctypes as C, ctypes.wintypes as W, msvcrt, sys, time
path, name = sys.argv[1:3]
secs, limit = int(sys.argv[3]) if len(sys.argv) > 3 else 60, int(sys.argv[4]) if len(sys.argv) > 4 else 300
u, k = C.windll.user32, C.windll.kernel32
k.GetConsoleWindow.restype = W.HWND
u.SetWindowPos.argtypes = [W.HWND, W.HWND, C.c_int, C.c_int, C.c_int, C.c_int, C.c_uint]


class LII(C.Structure): _fields_ = [("n", C.c_uint), ("t", C.c_uint)]


def idle():
    li = LII(8); u.GetLastInputInfo(C.byref(li))
    return (k.GetTickCount() - li.t & 0xffffffff) / 1000


def window_of(pid):
    found = []
    def each(h, _):
        p = W.DWORD(); u.GetWindowThreadProcessId(h, C.byref(p))
        if p.value == pid and u.IsWindowVisible(h): found.append(h)
        return True
    u.EnumWindows(C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)(each), 0)
    return found[0] if found else None


k.SetConsoleTitleW("pop-unsealed test")
me = k.GetConsoleWindow()
if me: u.SetWindowPos(me, W.HWND(-1), 0, 0, 0, 0, 0x13)  # on top, but without taking the keyboard from what is being typed
print("Game test: %s\n\nIt presses keys or takes long: please leave mouse and keyboard alone while it runs.\n" % name)
print("  Enter   start now (click this window first)\n  Esc     do not run it\n")
t = time.time()
while True:
    key = msvcrt.getwch() if msvcrt.kbhit() else ""
    if key == "\r": break
    if key == "\x1b": sys.exit(1)
    left = secs - idle()
    if left <= 0: break
    if time.time() - t > limit: sys.exit(2)
    print("\r  Starts by itself after %2d s without input. " % (left + 1), end="", flush=True)
    time.sleep(0.1)
open(path, "w").write("go")
print("\n\n  Starting ...")
t = time.time()
while time.time() - t < 40:  # the game's window
    s = open(path).read().split()
    if len(s) > 1 and (h := window_of(int(s[1]))):
        time.sleep(0.5); u.SetForegroundWindow(h); time.sleep(1)
        if u.GetForegroundWindow() == h: break
    time.sleep(0.3)
