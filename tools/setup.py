"""Install, repair or remove pop-unsealed in a game folder. The release's Setup.exe runs this; it also works from a checkout.

Usage: python tools/setup.py find
       python tools/setup.py scan [--files PATH]
       python tools/setup.py install --game DIR [--files PATH]
       python tools/setup.py install --game DIR --improvements [--remove-epilogue]
       python tools/setup.py state --game DIR
       python tools/setup.py check --game DIR
       python tools/setup.py overlay --game DIR [--set allow|restore]
       python tools/setup.py uninstall --game DIR [--restore-overlay]

  --files   a folder (default: assets, next to Setup.exe) that has, anywhere in it, the Epilogue for Xbox 360 or PS3: the downloaded package (one
            file) or its files
  --improvements  without the Epilogue: only what the mod adds to the main game (cutscene skip, launcher skip, window modes). If the
            Epilogue is installed this is refused, unless --remove-epilogue says to remove it
  state     what is installed: "state TAB epilogue|improvements|none TAB version"
  overlay   Steam version: may Steam's overlay run in the game (see tools/steam_overlay.py)? Prints "overlay TAB blocked", "allowed" or
            "ours" (allowed by Setup); --set changes it. --restore-overlay: uninstall also switches it off again
  install also repairs and updates. The files are converted again only when they are missing, damaged or from another converter; only then
  the Epilogue has to be in --files. Settings (unsealed.ini) are kept; new ones are added.

Output: plain lines; "@ N text" is progress in percent. Exit code 0, or 1 after a line that starts with "error: "
(a tab in it is a line break).
Everything temporary is in <game>\\unsealed\\tmp and is removed at the end. Installed files are listed in <game>\\unsealed\\files.json.
"""
import argparse
import ctypes
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import time
import traceback

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import games  # noqa: E402
import portdata  # noqa: E402
import ps3pkg  # noqa: E402
import steam_overlay  # noqa: E402
import stfs  # noqa: E402

ROOT = os.path.dirname(TOOLS)
RELEASE = os.path.join(ROOT, "files")  # only in a release; laid out like the game folder, so that it can be copied there by hand
BUILD = os.path.join(ROOT, "out", "build", "pc")
if os.path.isdir(RELEASE):
    OWN = {"dinput8.dll": os.path.join(RELEASE, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(RELEASE, "Launcher", "d3d9.dll")}
    TEMPLATE = os.path.join(RELEASE, "unsealed.ini")
else:
    OWN = {"dinput8.dll": os.path.join(BUILD, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(BUILD, "launcher", "d3d9.dll")}
    TEMPLATE = os.path.join(ROOT, "src", "unsealed.ini")
EXPECTED = os.path.join(portdata.DIR, "expected.json")  # converter_id and {file: sha256} of the converted files that were tried in the game
EXPECTED_KEYS = {"x360": "files", "ps3": "ps3_files"}  # platform of the Epilogue -> where its hashes are
FFMPEG = os.path.join(ROOT, "ffmpeg" if os.path.isdir(RELEASE) else r"out\build\ffmpeg", "ffmpeg.exe")
OWN_DIR = "unsealed"  # the mod's folder in the game folder
ICONS = os.path.join(OWN_DIR, "buttons")  # folder with one folder per icon pack, see src/input/buttons.cpp; ours comes from tools/buttons.py
ICONS_FROM = os.path.join(RELEASE if os.path.isdir(RELEASE) else os.path.join(ROOT, "out", "build"), ICONS)
FXHOST = os.path.join(ROOT, "out", "build", "fxhost", "fxhost.exe")
LANGUAGES = {"Eng": "English", "Fre": "French", "Ger": "German", "Ita": "Italian", "Spa": "Spanish"}
# what every complete copy of the game has (Steam, GOG, and Ubisoft Connect); the same list is in src/core/main.cpp
GAME_FILES = [f"DataPC{n}.forge" for n in ("", "_DE", "_Default", "_Ext", "_HC", "_JCT", "_lod", "_LR", "_OB", "_POP0WORLD", "_POP0WORLD_Ext", "_RC",
                                           "_StreamedSounds", *("_StreamedSounds" + n for n in LANGUAGES))]
SHADERS = "EKShadersPC_dlc.bin"
LOADER, ASI = "dinput8.dll", "unsealed.asi"  # the second name when an ASI loader of another mod has the first
CONVERTED = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge", "DataPC_StreamedSounds_dlc.forge"] + [
    f"DataPC_StreamedSounds{n}_dlc.forge" for n in LANGUAGES] + [SHADERS]
MANIFEST, TEMP, LOGS = (os.path.join(OWN_DIR, f) for f in ("files.json", "tmp", "logs"))
SETTINGS = "unsealed.ini"
# Part of Microsoft's DirectX End-User Runtime web installer.
D3DX_URL, D3DX_CAB = "https://download.microsoft.com/download/1/7/1/1718CCC4-6315-4D8E-9543-8E28A4E18C4C/", "Aug2008_d3dx9_39_x86.cab"
D3DX_SHA256 = "5d29988cad858f754ecc62c3d30de555f82cc21b5b26c448b890295e9b7bee82"
LINUX_SETUP, LINUX_FIX = "setup.sh", "fix_steam_overlay.sh"  # from src/setup
LAUNCH_OPTION = 'WINEDLLOVERRIDES="dinput8=n,b" %command%'
TITLE = 0x5553080C
PS3_CONTENT = "-POP0DLCEPILOGUE1"  # end of the content ID, in Europe and the USA
GB = 1 << 30


class Problem(Exception):
    """Something the player can act on"""


class NoEpilogue(Problem):
    pass


changing = False  # the game folder is being changed: an error from here on leaves it half done


def say(text):
    print(text, flush=True)


def progress(percent, text):
    say(f"@ {percent} {text}")


def sha256(path):
    with open(path, "rb") as fh:
        return hashlib.file_digest(fh, "sha256").hexdigest()


def version():
    try:
        with open(os.path.join(TOOLS, "version.txt"), encoding="utf-8") as fh:
            return fh.read().strip()
    except OSError:
        return "dev"


# ---------------------------------------------------------------- the game folder

def missing_files(game):
    """Of the game's own forges: some copies have the voices of one language only. The Epilogue can be installed without those."""
    return [f for f in GAME_FILES if not os.path.exists(os.path.join(game, f))]


def missing_note(missing):
    """Short, because Setup's window shows it in a message box. The names of the files are in the logs."""
    voices = [name for n, name in LANGUAGES.items() if f"DataPC_StreamedSounds{n}.forge" in missing]
    if len(voices) < len(missing):
        return f"note: files of the game are missing ({len(missing)}), so parts of it may not work. unsealed.log lists them after the next start."
    text = " or ".join(voices) if len(voices) < 3 else ", ".join(voices[:-1]) + ", or " + voices[-1]
    return f"note: this copy of the game has no {text} voices."


def check_game(game):
    if not all(os.path.exists(os.path.join(game, f)) for f in ("DataPC.forge", "ekshaderspccompress.bin")):
        raise Problem(f"Prince of Persia (2008) was not found in {game}")


def check_not_running(game):
    """Windows does not open a running program or a loaded DLL for writing. It refuses read-only files as well, even to an administrator, and
    those of the retail version may be read-only: they say nothing. The mod's DLL is never read-only and shows a running game too."""
    for name in os.listdir(game):
        path = os.path.join(game, name)
        if (name.lower().endswith(".exe") and name.lower().startswith("prince") or name.lower() in (LOADER, ASI)) and os.access(path, os.W_OK):
            try:
                with open(path, "r+b"):
                    pass
            except PermissionError:
                raise Problem("The game folder cannot be changed. Close the game if it is running; otherwise start Setup as administrator.")


def is_loader(path):
    """dinput8.dll and d3d9.dll are common names: is this one ours?"""
    with open(path, "rb") as fh:
        d = fh.read()
    return b"unsealed.ini" in d or "unsealed.ini".encode("utf-16-le") in d


def loader_name(game):
    """dinput8.dll, or unsealed.asi when that name is taken by a program that loads .asi files."""
    path = os.path.join(game, LOADER)
    if not os.path.exists(path) or is_loader(path):
        return LOADER
    with open(path, "rb") as fh:
        d = fh.read().lower()
    if b".asi" in d or ".asi".encode("utf-16-le") in d:
        return ASI
    raise Problem("There is a dinput8.dll of another mod in the game folder, and it does not load .asi files. Remove that mod first, or add an ASI loader.")


def manifest(game):
    try:
        with open(os.path.join(game, MANIFEST), encoding="utf-8") as fh:
            m = json.load(fh)
        return m if isinstance(m.get("files"), dict) else {"files": {}}
    except (OSError, ValueError, AttributeError):
        return {"files": {}}


def own_files(game, m):
    """The files in the game folder that belong to the mod, also those of an installation without a list."""
    def there(f):
        return os.path.exists(os.path.join(game, f))

    # another mod may have replaced a DLL since: look into it, whatever the list says
    out = [f for f in (LOADER, ASI, r"Launcher\d3d9.dll") if there(f) and is_loader(os.path.join(game, f))]
    adopted = LOADER in out or ASI in out
    out += [f for f in CONVERTED if there(f) and (f in m["files"] or adopted)]
    return out + [f for f in m["files"] if f.startswith(ICONS + os.sep) and intact(game, m, [f])]  # a changed icon is the player's


def remove_empty(game):
    for d in (LOGS, OWN_DIR):
        d = os.path.join(game, d)
        if os.path.isdir(d) and not os.listdir(d):
            os.rmdir(d)


def our_icons():
    """[path in the game folder] of the icons that come with this version"""
    return [os.path.join(ICONS, os.path.relpath(p, ICONS_FROM)) for p in sorted(glob.glob(os.path.join(glob.escape(ICONS_FROM), "*", "*.png")))]


def installed(game, m):
    """-> "epilogue" (also when some or all of its files are damaged or gone), "improvements" or "none" """
    files = set(own_files(game, m)) | set(m["files"])
    return "epilogue" if files & set(CONVERTED) else "improvements" if files else "none"


def intact(game, m, names):
    for f in names:
        want, path = m["files"].get(f), os.path.join(game, f)
        if not want or not os.path.exists(path) or os.path.getsize(path) != want["size"] or sha256(path) != want["sha256"]:
            return False
    return True


# ---------------------------------------------------------------- the player's files of the Epilogue

def known_files():
    """{"x360" or "ps3": {name: sha256}} of the DLC's files"""
    t = portdata.tables()
    return {"x360": t["dlc_files"], "ps3": t["ps3_dlc_files"]}


def magic(path, n):
    try:
        with open(path, "rb") as fh:
            return fh.read(n)
    except OSError:
        return b""


def open_package(path):
    """-> (platform, package, {name in known_files: its entry}), or None if it is not one of the Epilogue"""
    m = magic(path, 4)
    if m in (b"LIVE", b"PIRS", b"CON "):
        p, platform = stfs.Package(path), "x360"
        ours = p.title_id == TITLE
    elif m == ps3pkg.MAGIC:  # the main game's package from the store has another build of the Epilogue in it
        p, platform = ps3pkg.Package(path), "ps3"
        ours = p.content_id.endswith(PS3_CONTENT)
    else:
        return None
    files = {n.rpartition("/")[2]: e for n, e in p.files.items()}
    return (platform, p, files) if ours and set(known_files()[platform]) <= set(files) else None


def scan(path):
    """-> None or (platform, package or {name: path}), what get_dlc takes. path: a folder, searched with its subfolders, or one file.
    With the files of both consoles there it is the Xbox 360's: the port was made and tried with those."""
    known = known_files()
    names = {n.lower(): (platform, n) for platform, files in known.items() for n in files}
    loose, packages, archives = {platform: {} for platform in known}, {}, []
    if os.path.isdir(path):
        walk = ((d, files) for d, _, files in os.walk(path))
    else:
        walk = [(os.path.dirname(path), [os.path.basename(path)])]
    for d, files in walk:
        for f in files:
            p = os.path.join(d, f)
            if f.lower() in names:
                platform, n = names[f.lower()]
                loose[platform].setdefault(n, p)
            elif f.lower().endswith((".zip", ".7z", ".rar")):
                archives.append(p)
            else:
                try:
                    if found := open_package(p):
                        packages.setdefault(found[0], p)
                except (stfs.PackageError, ps3pkg.PackageError, OSError) as e:
                    say(f"note: {p}: {e}")
    for platform in known:
        if platform in packages:
            return platform, packages[platform]
        if set(loose[platform]) == set(known[platform]):
            return platform, loose[platform]
    if archives:
        say("note: there are packed files here that have to be unpacked first: " + ", ".join(os.path.basename(a) for a in archives[:3]))
    return None


def get_dlc(found, out):
    """Put the DLC's files into the folder `out`, checked. found: from scan()."""
    platform, source = found
    try:
        _, package, entries = open_package(source) if isinstance(source, str) else (None, None, None)
        for n, want in known_files()[platform].items():
            path = os.path.join(out, n)
            if package:
                package.extract(entries[n], path)
            else:
                shutil.copyfile(source[n], path)
            if sha256(path) != want:
                raise Problem(f"{n if package else source[n]} is damaged or from a different version of the Epilogue")
    except (stfs.PackageError, ps3pkg.PackageError) as e:
        raise Problem(f"{source}: {e}")


# ---------------------------------------------------------------- converting

def converter_id():
    """Changes with everything that can change the converted files."""
    h = hashlib.sha256()
    names = ["convert", "convert_handlers", "audio", "shaders", "objindex", "portdata", "datafile", "forge", "x360tex", "ps3", "ubi_ima"]
    files = [os.path.join(TOOLS, n + ".py") for n in names] + [os.path.join(portdata.DIR, n) for n in sorted(os.listdir(portdata.DIR))
                                                                           if n not in ("expected.json", "tu_functions.tsv", "sfx-gaps.zip")]  # sfx-gaps.zip: below
    for p in files + [f for f in (FFMPEG, portdata.SFX_GAPS) if os.path.exists(f)]:
        with open(p, "rb") as fh:
            h.update(fh.read().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:16]


def unpack_cab(cab, name, dst):
    """One file out of a cabinet, with Windows' own setupapi (Wine has it too). -> True if it was there"""
    class Info(ctypes.Structure):  # FILE_IN_CABINET_INFO_W
        _fields_ = [("name", ctypes.c_wchar_p), ("size", ctypes.c_uint32), ("error", ctypes.c_uint32), ("date", ctypes.c_uint16),
                    ("time", ctypes.c_uint16), ("attributes", ctypes.c_uint16), ("target", ctypes.c_wchar * 260)]

    @ctypes.WINFUNCTYPE(ctypes.c_uint, ctypes.c_void_p, ctypes.c_uint, ctypes.c_size_t, ctypes.c_size_t)
    def each(_, message, p1, p2):
        if message != 0x11:  # SPFILENOTIFY_FILEINCABINET
            return 0
        info = Info.from_address(p1)
        if info.name.lower() != name:
            return 2  # FILEOP_SKIP
        info.target = dst
        return 1  # FILEOP_DOIT

    if len(dst) >= 260:
        return False
    iterate = ctypes.WinDLL("setupapi").SetupIterateCabinetW
    iterate.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, type(each), ctypes.c_void_p]
    return bool(iterate(cab, 0, each, None)) and os.path.exists(dst)


def find_compiler(game, source, tmp):
    """The shaders need Microsoft's d3dx9_39.dll (32-bit): it is not in every Windows, and Wine and Proton have one of their own that cannot compile
    them. The Steam version brings it along (DirectX folder), the GOG version does not. fxhost.exe loads the copy that UNSEALED_D3DX names;
    its name is another one, else Wine would take its own."""
    dll = os.path.join(tmp, "unsealed_d3dx.dll")

    def right():
        return os.path.exists(dll) and sha256(dll) == D3DX_SHA256

    system = os.path.join(os.environ["SystemRoot"], "SysWOW64", "d3dx9_39.dll")
    for folder in (os.path.join(game, "DirectX"), source):  # the second one for a computer without internet
        cab = os.path.join(folder, D3DX_CAB)
        if not right() and os.path.exists(cab):
            unpack_cab(cab, "d3dx9_39.dll", dll)
    if not right() and os.path.exists(system):
        shutil.copyfile(system, dll)
    if not right():
        progress(2, "Downloading d3dx9_39.dll from Microsoft")
        cab = os.path.join(tmp, D3DX_CAB)
        # Windows' own function: the packed Python has no TLS
        if ctypes.WinDLL("urlmon").URLDownloadToFileW(None, ctypes.c_wchar_p(D3DX_URL + D3DX_CAB), ctypes.c_wchar_p(cab), 0, None) == 0:
            unpack_cab(cab, "d3dx9_39.dll", dll)
    if not right():
        raise Problem("The Epilogue's shaders cannot be built without d3dx9_39.dll of DirectX 9, and it could not be downloaded from Microsoft. Connect to the "
                      f"internet and try again, or download this file and put it into the folder {source}\n\n{D3DX_URL}{D3DX_CAB}")
    os.environ["UNSEALED_D3DX"] = os.path.abspath(dll)


def run(script, args, log, on_line, cwd, before_retry=lambda: None):
    """Under Wine the converter crashed once in a while (page fault inside Wine, cause not known): then it is started again. Errors that it reports
    itself, with exit code 1, are not tried again."""
    for left in (2, 1, 0):
        code = run_once(script, args, log, on_line, cwd)
        if not code:
            return
        log.write(f"{script}: exit code {code:#x}\n")
        if code < 0xC0000000 or not left or not games.on_wine():
            log.flush()
            raise Problem(f"Converting failed ({script}). Details: {log.name}")
        say("note: the converter crashed and is started again.")
        before_retry()


def run_once(script, args, log, on_line, cwd):
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1")
    if os.path.exists(FFMPEG):
        env["UNSEALED_FFMPEG"] = FFMPEG
    p = subprocess.Popen([sys.executable, os.path.join(TOOLS, script), *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env, cwd=cwd,
                         encoding="utf-8", errors="replace", creationflags=subprocess.CREATE_NO_WINDOW)
    for line in p.stdout:
        log.write(line)
        on_line(line)
    return p.wait()


# Part of the progress bar for each step, by the time it took with 8 threads (notes/installer.md)
PHASES = {"read": (5, 17), "compare": (17, 24), "sounds": (24, 67), "write": (67, 83), "shaders": (83, 94)}
started = {}  # step -> when it began


def step(phase, done, total, text):
    started.setdefault(phase, time.monotonic())
    first, last = PHASES[phase]
    progress(first + (last - first) * min(done, total) // max(total, 1), text)


def times():
    """How long each step took"""
    steps = [*started.items(), ("", time.monotonic())]
    return ", ".join(f"{name} {end - begin:.0f} s" for (name, begin), (_, end) in zip(steps, steps[1:]))


def convert(game, dlc, tmp, log):
    out = os.path.join(tmp, "out")
    os.makedirs(out)
    started.clear()
    step("read", 0, 1, "Reading the game's files")

    written = 0
    size = sum(os.path.getsize(os.path.join(dlc, f)) for f in os.listdir(dlc) if f.endswith(".forge"))
    cache = os.path.join(tmp, "cache")

    def before_retry():  # the finished sounds and the index are complete files, the rest may be cut off
        nonlocal written
        written = 0
        for f in [os.path.join(out, f) for f in os.listdir(out)] + glob.glob(os.path.join(glob.escape(cache), "*.pkl")):
            os.remove(f)

    def on_convert(line):
        nonlocal written
        if m := re.match(r"  read (\d+)/(\d+) MB$", line):
            step("read", int(m[1]), int(m[2]), f"Reading the game's files, {int(m[1]):,} of {int(m[2]):,} MB")
        elif line.startswith("id remap: "):
            step("compare", 0, 1, "Comparing sounds with the game's")
        elif " DLC SoundBaos take their BAOs from the PC" in line:  # the layered music is next, then the numbered ones
            step("sounds", 0, 1, "Converting sounds")
        elif m := re.match(r"  (\d+)/(\d+)$", line):
            step("sounds", int(m[1]), int(m[2]), f"Converting sounds, {int(m[1]):,} of {int(m[2]):,}")
        elif " -> DataPC" in line:
            step("write", written, size, "Writing the Epilogue's files")
            for d in glob.glob(os.path.join(glob.escape(tmp), "index", "*.sounds")):  # 1.1 GB, not needed any more
                shutil.rmtree(d, ignore_errors=True)
        elif m := re.match(r"  .+: (\d+) -> \d+$", line):
            before, written = written, written + int(m[1])
            if before >> 23 != written >> 23:
                step("write", written, size, f"Writing the Epilogue's files, {written >> 20:,} of {size >> 20:,} MB")

    # Started in the game's folder with paths relative to it: the converter looks for files with glob, which takes [ and ] in a folder's name
    # ("Prince of Persia [2008]") for a wildcard and finds nothing. Changing it there would make every player convert again (converter_id).
    dlc_dir, out_dir, cache_dir, index_dir = (os.path.relpath(p, game) for p in (dlc, out, cache, os.path.join(tmp, "index")))
    run("convert.py", ["--dlc-dir", dlc_dir, "--pc-dir", ".", "--pc-tag", "game", "--out", out_dir, "--cache", cache_dir, "--index", index_dir],
        log, on_convert, game, before_retry)
    step("shaders", 0, 1, "Building shaders")

    def on_shaders(line):
        if m := re.match(r"  (\d+) / (\d+)$", line):
            step("shaders", int(m[1]), int(m[2]), f"Building shaders, {int(m[1]):,} of {int(m[2]):,}")

    run("shaders.py", ["build", "--dlc-dir", dlc_dir, "--pc-dir", ".", "--out", os.path.join(out_dir, SHADERS), "--jobs", str(max(1, (os.cpu_count() or 2) - 1))],
        log, on_shaders, game)
    if not os.path.isdir(RELEASE):  # for developers
        say("Time: " + times())
    return out


def expected():
    """[{file: sha256}] of what this converter makes from the Xbox 360's and the PS3's files, [] if data/expected.json is from another one (a checkout)"""
    try:
        with open(EXPECTED, encoding="utf-8") as fh:
            e = json.load(fh)
    except OSError:
        return []
    return [e[k] for k in EXPECTED_KEYS.values() if k in e] if e["converter"] == converter_id() else []


def up_to_date(game, m):
    """Would converting again give the same files? Then the player does not need the Epilogue's package for an update."""
    if not intact(game, m, CONVERTED):
        return False
    return m.get("converter") == converter_id() or {f: m["files"][f]["sha256"] for f in CONVERTED} in expected()


def verify_result(hashes):
    # the set it is nearest to: the two have only a few files in common
    if wrong := min(([f for f in CONVERTED if hashes[f]["sha256"] != want[f]] for want in expected()), key=len, default=[]):
        say("note: these files differ from the ones that were tested: " + ", ".join(wrong))


# ---------------------------------------------------------------- commands

def install(game, source, epilogue=True, remove_epilogue=False):
    """epilogue: with it, or only the improvements. Going back to only the improvements removes it, if remove_epilogue allows that."""
    check_game(game)
    check_not_running(game)
    m = manifest(game)
    ours = own_files(game, m)
    before = installed(game, m)
    loader = loader_name(game)
    if foreign := [f for f in CONVERTED if os.path.exists(os.path.join(game, f)) and f not in ours]:
        raise Problem("These files are in the game folder, but not from this mod: " + ", ".join(foreign))
    if not epilogue and before == "epilogue" and not remove_epilogue:
        raise Problem("The Epilogue is installed. To have only the improvements it has to be removed (--remove-epilogue).")
    tmp = os.path.join(game, TEMP)
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    os.makedirs(os.path.join(game, LOGS), exist_ok=True)
    log_path = os.path.join(game, LOGS, "setup.log")
    try:
        with open(log_path, "w", encoding="utf-8") as log:
            log.write(f"pop-unsealed Setup {version()}, {'Epilogue' if epilogue else 'improvements only'}, before: {before}\n")
            if missing := missing_files(game):
                log.write("files of the game are missing: " + ", ".join(missing) + "\n")
                say(missing_note(missing))
            files, out, converter, platform = {}, None, None, None
            progress(1, "Checking what is installed")
            if epilogue:
                files, converter, platform = dict(m["files"]), converter_id(), m.get("epilogue", "x360")
                if up_to_date(game, m):
                    say("The Epilogue's files are complete, only the mod itself is renewed.")
                else:
                    out, platform = make_epilogue(game, source, m, before, tmp, log)
                    progress(94, "Checking the result")
                    for f in CONVERTED:
                        p = os.path.join(out, f)
                        files[f] = {"size": os.path.getsize(p), "sha256": sha256(p)}
                    verify_result(files)
            progress(97, "Installing")
            place(game, tmp, out, files, m, loader, converter, platform)
            if not epilogue:  # the world first: without it the loader leaves the rest alone
                for f in [f for f in CONVERTED if f in ours]:
                    os.remove(os.path.join(game, f))
    except NoEpilogue:
        os.remove(log_path)
        raise
    except Exception:
        with open(log_path, "a", encoding="utf-8") as log:
            traceback.print_exc(file=log)
        raise
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
        remove_empty(game)
    os.remove(log_path)  # kept only after a failure
    remove_empty(game)
    say("\n" + ("pop-unsealed and the Epilogue are installed." if epilogue else "pop-unsealed is installed, without the Epilogue."))
    if games.on_wine() and loader == LOADER:
        say("\nLinux and Steam Deck: the mod only loads with this in the game's launch options in Steam "
            "(right click on the game > Properties > General). Setup's window has a button to copy it:\n\n" + LAUNCH_OPTION)
    progress(100, "Done")


def make_epilogue(game, source, m, before, tmp, log):
    """-> the folder with the converted files, and which console's Epilogue they are from"""
    dlc = scan(source)
    if not dlc:
        if before != "epilogue":
            raise NoEpilogue(f"The Epilogue for Xbox 360 or PS3 was not found in {source}\n\nCopy it there or choose its folder. "
                             'Without it, choose "Improvements only".')
        why = "This version of the mod converts the Epilogue differently" if intact(game, m, CONVERTED) else \
            "Files of the installed Epilogue are missing or damaged"
        raise NoEpilogue(f"{why}, so it has to be converted again. That needs the Epilogue for Xbox 360 or PS3, which was not found in {source}\n\n"
                         "Copy it there or choose its folder. Your installation was not changed.")
    if shutil.disk_usage(game).free < 4 * GB:
        raise Problem("Not enough space on the game's drive: 4 GB are needed while installing, 1.2 GB afterwards.")
    find_compiler(game, source, tmp)
    log.write(f"Epilogue: {dlc[0]}\n")
    files = os.path.join(tmp, "dlc")
    os.makedirs(files)
    progress(3, "Unpacking the Epilogue")
    get_dlc(dlc, files)
    return convert(game, files, tmp, log), dlc[0]


def ini_sections(lines):
    """[(name, index of the header line, index after its last line)]; the game reads names without regard to case"""
    heads = [(i, m[1].strip().lower()) for i, line in enumerate(lines) if (m := re.match(r"\s*\[([^\]]*)\]", line))]
    return [(name, i, heads[k + 1][0] if k + 1 < len(heads) else len(lines)) for k, (i, name) in enumerate(heads)]


def ini_key(line):
    m = re.match(r"\s*([^;\[=\s][^=]*?)\s*=", line)
    return m[1].lower() if m else None


def add_settings(path, tmp):
    """Add the template's settings that the player's file lacks, with their comments. What is there stays as it is, byte for byte."""
    with open(path, "rb") as fh:
        raw = fh.read()
    if raw[:2] in (b"\xff\xfe", b"\xfe\xff"):
        say("note: unsealed.ini is saved as UTF-16; new settings are not added to it.")
        return
    text = raw.decode("latin-1")  # any byte survives
    eol = "\r\n" if "\r\n" in text or "\n" not in text else "\n"
    lines = text.splitlines(keepends=True) if "\x85" not in text else re.findall(r"[^\n]*\n|[^\n]+", text)
    with open(TEMPLATE, encoding="utf-8") as fh:
        template = fh.read().splitlines()
    added = []
    for name, head, end in ini_sections(template):
        block = []  # comments above a setting belong to it
        for line in template[head + 1:end]:
            block = block + [line] if line.strip() else []
            key = ini_key(line)
            if not key:
                continue
            new, block = block, []
            mine = next((s for s in ini_sections(lines) if s[0] == name), None)  # the game reads the first one of a name
            if mine and any(ini_key(x) == key for x in lines[mine[1] + 1:mine[2]]):
                continue
            if mine:
                at = mine[2]
                while not lines[at - 1].strip():
                    at -= 1
            else:
                at, new = len(lines), ["", template[head].strip()] + new
            if at and not lines[at - 1].endswith("\n"):
                lines[at - 1] += eol
            lines[at:at] = [x + eol for x in new]
            added.append(template[head].strip() + " " + line.strip())
    if added:
        new = os.path.join(tmp, SETTINGS)
        with open(new, "wb") as fh:
            fh.write("".join(lines).encode("latin-1"))
        os.replace(new, path)
        say("New settings in unsealed.ini: " + ", ".join(added))


def place(game, tmp, out, files, old, loader, converter, platform):
    """Copies aside first, then renames: the loader comes last, so a stop half way leaves a game that starts."""
    global changing
    changing = True
    ready = []
    other = ASI if loader == LOADER else LOADER
    files.pop(other, None)
    if loader == ASI:
        say("note: dinput8.dll belongs to another mod that loads .asi files, so this one is installed as unsealed.asi.")
    elif other in own_files(game, old):
        os.remove(os.path.join(game, other))
    for f, src in OWN.items():
        f = loader if f == LOADER else f
        dst = os.path.join(game, f)
        if f != loader and (not os.path.isdir(os.path.dirname(dst)) or os.path.exists(dst) and not is_loader(dst)):
            say(f"note: {f} is not installed, the Ubisoft launcher stays.")
            files.pop(f, None)
            continue
        new = os.path.join(tmp, os.path.basename(f))
        shutil.copyfile(src, new)
        files[f] = {"size": os.path.getsize(new), "sha256": sha256(new)}
        ready.append((new, dst))
    for f in our_icons():
        new, dst = os.path.join(tmp, f), os.path.join(game, f)
        os.makedirs(os.path.dirname(new), exist_ok=True)
        shutil.copyfile(os.path.join(ICONS_FROM, os.path.relpath(f, ICONS)), new)
        if os.path.exists(dst) and not intact(game, old, [f]) and sha256(dst) != sha256(new):
            say(f"note: {f} was changed, it stays as it is.")
            files.pop(f, None)
            continue
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        files[f] = {"size": os.path.getsize(new), "sha256": sha256(new)}
        ready.append((new, dst))
    if out:
        ready += [(os.path.join(out, f), os.path.join(game, f)) for f in CONVERTED]
    ready.sort(key=lambda r: os.path.basename(r[1]) == loader)
    settings = os.path.join(game, SETTINGS)
    template = old.get("settings")
    if not os.path.exists(settings) or sha256(settings) == template:  # never touched by the player
        shutil.copyfile(TEMPLATE, settings)
        template = sha256(settings)
    else:
        add_settings(settings, tmp)
    listing = os.path.join(tmp, os.path.basename(MANIFEST))
    with open(listing, "w", encoding="utf-8") as fh:
        json.dump({"version": version(), "converter": converter, "epilogue": platform, "settings": template, "files": files,
                   "steam_overlay": old.get("steam_overlay")}, fh, indent=1)
    os.replace(listing, os.path.join(game, MANIFEST))
    for new, dst in ready:
        os.replace(new, dst)


def check(game):
    check_game(game)
    m = manifest(game)
    bad = [f for f in m["files"] if not intact(game, m, [f])]
    if not m["files"]:
        raise Problem("The mod is not installed.")
    if bad:
        raise Problem("Missing or changed: " + ", ".join(bad))
    say("Everything is in place.")


def write_manifest(game, m):
    path = os.path.join(game, MANIFEST)
    with open(path + ".new", "w", encoding="utf-8") as fh:
        json.dump(m, fh, indent=1)
    os.replace(path + ".new", path)


def switch_on_overlay(game):
    """[Steam] Overlay=1 in the player's unsealed.ini; the rest stays byte for byte."""
    path = os.path.join(game, SETTINGS)
    try:
        with open(path, "rb") as fh:
            lines = fh.read().decode("latin-1").split("\n")
    except FileNotFoundError:
        lines = []
    section = next((s for s in ini_sections(lines) if s[0] == "steam"), None)
    at = next((i for i in range(section[1] + 1, section[2]) if ini_key(lines[i]) == "overlay"), None) if section else None
    if at is None:
        raise Problem("unsealed.ini in the game folder has no setting Steam.Overlay. Choose Install or repair first.")
    new = re.sub(r"=[ \t]*[^\s;]*", "=1", lines[at], count=1)
    if new != lines[at]:
        lines[at] = new
        with open(path + ".new", "wb") as fh:
            fh.write("\n".join(lines).encode("latin-1"))
        os.replace(path + ".new", path)


def overlay(game, change):
    check_game(game)
    if games.on_wine():  # cannot see whether Steam runs, and it does
        raise Problem(f'Setup cannot do this on Linux, because Steam has to be closed for it.\n\nExit Steam, open the folder of Setup in the file manager and '
                      f'start "{LINUX_FIX}" there.')
    if not os.path.exists(os.path.join(game, "..", "..", f"appmanifest_{games.STEAM_APP}.acf")):
        raise Problem("This is only for the Steam version of the game, in Steam's own folder. In the GOG version added to Steam the Steam button "
                      "works by itself; set Overlay=1 in unsealed.ini there.")
    entry, m = steam_overlay.Entry(game), manifest(game)
    if not change:
        # another number: Steam has loaded newer data since, so the value is Valve's own
        ours = entry.allowed and m.get("steam_overlay") == entry.change
        say("overlay\t" + ("ours" if ours else "allowed" if entry.allowed else "blocked"))
        return
    steam_overlay.check_closed()
    if change == "allow":
        if not any(f in own_files(game, m) for f in (LOADER, ASI)):
            raise Problem("The mod is not installed. Choose Install or repair first: without it the controls stop working when the overlay closes.")
        switch_on_overlay(game)
    changed = entry.allowed != (change == "allow")
    entry.set(change == "allow")
    if changed and m["files"]:
        m["steam_overlay"] = entry.change if change == "allow" else None
        write_manifest(game, m)
    if change == "allow":
        say("Steam's overlay is allowed for the game, and Overlay=1 is set in unsealed.ini. You can start Steam now.")
    else:
        say("Steam's overlay is switched off for the game again, as Steam has it. Overlay in unsealed.ini was left as it is.")


def uninstall(game, restore_overlay=False):
    check_game(game)
    check_not_running(game)
    m = manifest(game)
    ours = own_files(game, m)
    if not ours and not m["files"]:
        if os.path.isdir(os.path.join(game, TEMP)):  # Setup was ended by force during the first installation
            shutil.rmtree(os.path.join(game, TEMP))
            remove_empty(game)
            say("The mod is not installed. Temporary files of Setup were removed.")
            return
        raise Problem("The mod is not installed.")
    if restore_overlay:  # first: it is refused while Steam runs, and then nothing should be removed
        overlay(game, "restore")
        say("")
    epilogue, notes = installed(game, m) == "epilogue", []
    if games.on_wine() and m.get("steam_overlay"):
        notes.append(f'Steam\'s overlay is still allowed for the game. To undo that too, exit Steam and start "{LINUX_FIX}" in the folder of Setup.')
    global changing
    changing = True
    for f in sorted(ours, key=lambda f: f not in (LOADER, ASI)):  # the loader first: without it the rest does nothing
        os.remove(os.path.join(game, f))
    icons = os.path.join(game, ICONS)
    for d in sorted(glob.glob(os.path.join(glob.escape(icons), "*", ""))) + [icons]:
        if os.path.isdir(d) and not os.listdir(d):
            os.rmdir(d)
    if os.path.isdir(icons):
        notes.append("Your button icons were kept: " + icons)
    settings = os.path.join(game, SETTINGS)
    if os.path.exists(settings):
        if sha256(settings) in (m.get("settings"), sha256(TEMPLATE)):
            os.remove(settings)
        else:
            notes.append("Your settings were kept: " + settings)
    if os.path.exists(os.path.join(game, MANIFEST)):
        os.remove(os.path.join(game, MANIFEST))
    for d in (TEMP, LOGS):
        shutil.rmtree(os.path.join(game, d), ignore_errors=True)
    remove_empty(game)
    say(("pop-unsealed and the Epilogue were" if epilogue else "pop-unsealed was") + " removed from the game. Your saved games are untouched.")
    if notes:
        say("\n" + "\n\n".join(notes))


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("find", "scan", "state", "install", "check", "overlay", "uninstall"))
    ap.add_argument("--game")
    ap.add_argument("--files", default=os.path.join(ROOT, "assets"))
    ap.add_argument("--improvements", action="store_true")
    ap.add_argument("--remove-epilogue", action="store_true")
    ap.add_argument("--set", choices=("allow", "restore"))
    ap.add_argument("--restore-overlay", action="store_true")
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    if a.command == "find":
        say(f"version\t{version()}")
        if games.on_wine():
            say(f"launch option\t{LAUNCH_OPTION}")
        for store, d in (("Steam", games.STEAM), ("GOG", games.GOG), ("Ubisoft", games.UBISOFT)):
            if d and os.path.exists(os.path.join(d, "DataPC.forge")):
                say(f"{store}\t{os.path.normpath(d)}\t{installed(d, manifest(d))}")
        return
    if a.command == "scan":
        if found := scan(a.files):
            platform, files = found
            say(f"epilogue\t{files if isinstance(files, str) else os.path.dirname(next(iter(files.values())))}\t{platform}")
        return
    if not a.game:
        ap.error("--game is needed")
    game = os.path.abspath(a.game)
    try:
        if a.command == "install":
            install(game, a.files, not a.improvements, a.remove_epilogue)
        elif a.command == "state":
            check_game(game)
            m = manifest(game)
            say(f"state\t{installed(game, m)}\t{m.get('version', '')}")
        elif a.command == "overlay":
            overlay(game, a.set)
        elif a.command == "uninstall":
            uninstall(game, a.restore_overlay)
        else:
            check(game)
    except (Problem, steam_overlay.Problem, OSError) as e:
        text = str(e)
        if isinstance(e, PermissionError):
            text = f"No permission to change {e.filename}. Close the game, or start Setup as administrator."
        if changing:
            text += "\n\nThis happened half way: run it again, so that the mod is complete or completely removed."
        say("error: " + text.replace("\n", "\t"))  # one line, the window makes new ones of the tabs
        sys.exit(1)


if __name__ == "__main__":
    main()
