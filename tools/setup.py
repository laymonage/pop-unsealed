"""Install, repair or remove pop-unsealed in a game folder. The release's Setup.exe runs this; it also works from a checkout.

Usage: python tools/setup.py find
       python tools/setup.py scan [--files PATH]
       python tools/setup.py install --game DIR [--files PATH] [--tweaks]
       python tools/setup.py check --game DIR
       python tools/setup.py overlay --game DIR [--set allow|restore]
       python tools/setup.py uninstall --game DIR [--restore-overlay]

  --files   a folder (default: assets, next to Setup.exe) that has, anywhere in it, the Epilogue for Xbox 360: the downloaded package (one
            file without extension) or its files
  --tweaks  without the Epilogue: only what the mod adds to the main game (cutscene skip, launcher skip, window modes)
  overlay   Steam version: may Steam's overlay run in the game (see tools/steam_overlay.py)? Prints "overlay TAB blocked", "allowed" or
            "ours" (allowed by Setup); --set changes it. --restore-overlay: uninstall also switches it off again
  install also repairs and updates. The files are converted again only when they are missing, damaged or from another converter; only then
  the Epilogue has to be in --files. Settings (unsealed.ini) are kept; new ones are added.

Output: plain lines; "@ N text" is progress in percent. Exit code 0; 1 after a line that starts with "error: "; 2 the same, but --tweaks
would work.
Everything temporary is in <game>\\unsealed_tmp and is removed at the end. Installed files are listed in <game>\\unsealed_files.json.
"""
import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys

TOOLS = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOLS)
import games  # noqa: E402
import portdata  # noqa: E402
import steam_overlay  # noqa: E402
import stfs  # noqa: E402

ROOT = os.path.dirname(TOOLS)
RELEASE = os.path.join(ROOT, "files")  # only in a release
BUILD = os.path.join(ROOT, "out", "build", "pc")
if os.path.isdir(RELEASE):
    OWN = {"dinput8.dll": os.path.join(RELEASE, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(RELEASE, "d3d9.dll")}
    TEMPLATE = os.path.join(RELEASE, "unsealed.ini")
else:
    OWN = {"dinput8.dll": os.path.join(BUILD, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(BUILD, "launcher", "d3d9.dll")}
    TEMPLATE = os.path.join(ROOT, "src", "unsealed.ini")
EXPECTED = os.path.join(portdata.DIR, "expected.json")  # converter_id and {file: sha256} of the converted files that were tried in the game
FFMPEG = os.path.join(ROOT, "ffmpeg" if os.path.isdir(RELEASE) else r"out\build\ffmpeg", "ffmpeg.exe")
LANGUAGES = ("Eng", "Fre", "Ger", "Ita", "Spa")
SHADERS = "EKShadersPC_dlc.bin"
LOADER, ASI = "dinput8.dll", "unsealed.asi"  # the second name when an ASI loader of another mod has the first
CONVERTED = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge", "DataPC_StreamedSounds_dlc.forge"] + [
    f"DataPC_StreamedSounds{n}_dlc.forge" for n in LANGUAGES] + [SHADERS]
MANIFEST, TEMP, SETTINGS = "unsealed_files.json", "unsealed_tmp", "unsealed.ini"
TITLE = 0x5553080C
GB = 1 << 30


class Problem(Exception):
    """Something the player can act on"""


class NoEpilogue(Problem):
    pass


def say(text):
    print(text, flush=True)


def progress(percent, text):
    say(f"@ {percent} {text}")


def sha256(path):
    with open(path, "rb") as fh:
        return hashlib.file_digest(fh, "sha256").hexdigest()


# ---------------------------------------------------------------- the game folder

def check_game(game):
    if not all(os.path.exists(os.path.join(game, f)) for f in ("DataPC.forge", "ekshaderspccompress.bin")):
        raise Problem(f"Prince of Persia (2008) was not found in {game}")


def check_not_running(game):
    for name in os.listdir(game):
        if name.lower().endswith(".exe") and name.lower().startswith("prince"):
            try:
                with open(os.path.join(game, name), "r+b"):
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
    return out + [f for f in CONVERTED if there(f) and (f in m["files"] or adopted)]


def intact(game, m, names):
    for f in names:
        want, path = m["files"].get(f), os.path.join(game, f)
        if not want or not os.path.exists(path) or os.path.getsize(path) != want["size"] or sha256(path) != want["sha256"]:
            return False
    return True


# ---------------------------------------------------------------- the player's Xbox 360 files

def known_files():
    """{name: sha256} of the DLC's files"""
    return portdata.tables()["dlc_files"]


def magic(path, n):
    try:
        with open(path, "rb") as fh:
            return fh.read(n)
    except OSError:
        return b""


def scan(path):
    """-> None or what get_dlc takes. path: a folder, searched with its subfolders, or one file."""
    known = known_files()
    names = {n.lower(): n for n in known}
    loose, package, archives = {}, None, []
    if os.path.isdir(path):
        walk = ((d, files) for d, _, files in os.walk(path))
    else:
        walk = [(os.path.dirname(path), [os.path.basename(path)])]
    for d, files in walk:
        for f in files:
            p = os.path.join(d, f)
            if f.lower() in names:
                loose.setdefault(names[f.lower()], p)
            elif f.lower().endswith((".zip", ".7z", ".rar")):
                archives.append(p)
            elif not package and magic(p, 4) in (b"LIVE", b"PIRS", b"CON "):
                try:
                    x = stfs.Package(p)
                    if x.title_id == TITLE and set(known) <= set(x.files):
                        package = p
                except (stfs.PackageError, OSError) as e:
                    say(f"note: {p}: {e}")
    if not package and set(loose) != set(known) and archives:
        say("note: there are packed files here that have to be unpacked first: " + ", ".join(os.path.basename(a) for a in archives[:3]))
    return package or (loose if set(loose) == set(known) else None)


def get_dlc(source, out):
    """Put the DLC's files into the folder `out`, checked. source: from scan()."""
    try:
        package = stfs.Package(source) if isinstance(source, str) else None
        for n, want in known_files().items():
            path = os.path.join(out, n)
            if package:
                package.extract(package.files[n], path)
            else:
                shutil.copyfile(source[n], path)
            if sha256(path) != want:
                raise Problem(f"{n if package else source[n]} is damaged or from a different version of the Epilogue")
    except stfs.PackageError as e:
        raise Problem(f"{source}: {e}")


# ---------------------------------------------------------------- converting

def converter_id():
    """Changes with everything that can change the converted files."""
    h = hashlib.sha256()
    names = ["convert", "convert_handlers", "audio", "shaders", "objindex", "portdata", "datafile", "forge", "x360tex"]
    files = [os.path.join(TOOLS, n + ".py") for n in names] + [os.path.join(portdata.DIR, n) for n in sorted(os.listdir(portdata.DIR))
                                                                           if n not in ("expected.json", "tu_functions.tsv")]
    for p in files + [f for f in (FFMPEG, portdata.WHISPERS) if os.path.exists(f)]:
        with open(p, "rb") as fh:
            h.update(fh.read().replace(b"\r\n", b"\n"))
    return h.hexdigest()[:16]


def run(script, args, log, on_line):
    env = dict(os.environ, PYTHONIOENCODING="utf-8", PYTHONUNBUFFERED="1")
    if os.path.exists(FFMPEG):
        env["UNSEALED_FFMPEG"] = FFMPEG
    p = subprocess.Popen([sys.executable, os.path.join(TOOLS, script), *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, env=env,
                         encoding="utf-8", errors="replace", creationflags=subprocess.CREATE_NO_WINDOW)
    for line in p.stdout:
        log.write(line)
        on_line(line)
    if p.wait():
        log.flush()
        raise Problem(f"Converting failed ({script}). Details: {log.name}")


def convert(game, dlc, tmp, log):
    out = os.path.join(tmp, "out")
    os.makedirs(out)
    progress(12, "Reading the game's files")

    indexed = 0

    def on_convert(line):
        nonlocal indexed
        if re.match(r"pc +DataPC\S+: \d+ rows", line):
            indexed += 1
            progress(12 + min(indexed, 16), "Reading the game's files")
        elif m := re.search(r"  (\d+)/(\d+)$", line):
            progress(30 + 40 * int(m[1]) // int(m[2]), "Converting sounds")
        elif m := re.search(r"(\S+) -> (DataPC\S+)", line):
            progress(75, f"Writing {m[2]}")

    run("convert.py", ["--dlc-dir", dlc, "--pc-dir", game, "--pc-tag", "game", "--out", out, "--cache", os.path.join(tmp, "cache"),
                       "--index", os.path.join(tmp, "index")], log, on_convert)
    progress(85, "Building shaders")
    run("shaders.py", ["build", "--dlc-dir", dlc, "--pc-dir", game, "--out", os.path.join(out, SHADERS)], log, lambda line: None)
    return out


def verify_result(hashes):
    if not os.path.exists(EXPECTED):
        return
    with open(EXPECTED, encoding="utf-8") as fh:
        want = json.load(fh)["files"]
    if wrong := [f for f in CONVERTED if hashes[f]["sha256"] != want[f]]:
        say("note: these files differ from the ones that were tested: " + ", ".join(wrong))


# ---------------------------------------------------------------- commands

def install(game, source, tweaks):
    check_game(game)
    check_not_running(game)
    m = manifest(game)
    ours = own_files(game, m)
    loader = loader_name(game)
    if foreign := [f for f in CONVERTED if os.path.exists(os.path.join(game, f)) and f not in ours]:
        raise Problem("These files are in the game folder, but not from this mod: " + ", ".join(foreign))
    tmp = os.path.join(game, TEMP)
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    log_path = os.path.join(game, "unsealed_setup.log")
    try:
        with open(log_path, "w", encoding="utf-8") as log:
            files = dict(m["files"])
            progress(1, "Checking what is installed")
            dlc = None if tweaks else scan(source)
            if tweaks:
                if set(ours) & set(CONVERTED):
                    raise Problem("The Epilogue is installed. Uninstall it first to have only the tweaks.")
                out, files = None, {}
            elif m.get("converter") == converter_id() and intact(game, m, CONVERTED):
                say("The converted files are complete, only the mod itself is renewed.")
                out = None
            else:
                if not dlc:
                    raise NoEpilogue(f"The Epilogue for Xbox 360 was not found in {source}")
                if shutil.disk_usage(game).free < 4 * GB:
                    raise Problem("Not enough space on the game's drive: 4 GB are needed while installing, 1.2 GB afterwards.")
                x360 = os.path.join(tmp, "dlc")
                os.makedirs(x360)
                progress(3, "Unpacking the Epilogue")
                get_dlc(dlc, x360)
                out = convert(game, x360, tmp, log)
                progress(94, "Checking the result")
                for f in CONVERTED:
                    p = os.path.join(out, f)
                    files[f] = {"size": os.path.getsize(p), "sha256": sha256(p)}
                verify_result(files)
            progress(97, "Installing")
            place(game, tmp, out, files, m, loader)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    os.remove(log_path)  # kept only after a failure
    progress(100, "Done")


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


def place(game, tmp, out, files, old, loader):
    """Copies aside first, then renames: the loader comes last, so a stop half way leaves a game that starts."""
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
    listing = os.path.join(tmp, MANIFEST)
    with open(listing, "w", encoding="utf-8") as fh:
        json.dump({"converter": converter_id() if out else old.get("converter"), "settings": template, "files": files,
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
    if not os.path.exists(os.path.join(game, "..", "..", f"appmanifest_{games.STEAM_APP}.acf")):
        raise Problem("This is only for the Steam version of the game, in Steam's own folder. In the GOG version added to Steam the Steam button "
                      "works by itself; set Overlay=1 in unsealed.ini there.")
    entry, m = steam_overlay.Entry(), manifest(game)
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
        raise Problem("The mod is not installed.")
    if restore_overlay:  # first: it is refused while Steam runs, and then nothing should be removed
        overlay(game, "restore")
    for f in sorted(ours, key=lambda f: f not in (LOADER, ASI)):  # the loader first: without it the rest does nothing
        os.remove(os.path.join(game, f))
    settings = os.path.join(game, SETTINGS)
    if os.path.exists(settings):
        if sha256(settings) in (m.get("settings"), sha256(TEMPLATE)):
            os.remove(settings)
        else:
            say("Your settings were kept: " + settings)
    for f in ("unsealed.log", "unsealed_setup.log", MANIFEST):
        if os.path.exists(os.path.join(game, f)):
            os.remove(os.path.join(game, f))
    shutil.rmtree(os.path.join(game, TEMP), ignore_errors=True)
    say("Removed. Your saved games are untouched.")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("command", choices=("find", "scan", "install", "check", "overlay", "uninstall"))
    ap.add_argument("--game")
    ap.add_argument("--files", default=os.path.join(ROOT, "assets"))
    ap.add_argument("--tweaks", action="store_true")
    ap.add_argument("--set", choices=("allow", "restore"))
    ap.add_argument("--restore-overlay", action="store_true")
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    if a.command == "find":
        for store, d in (("Steam", games.STEAM), ("GOG", games.GOG)):
            if d and os.path.exists(os.path.join(d, "DataPC.forge")):
                say(f"{store}\t{os.path.normpath(d)}\t{'installed' if own_files(d, manifest(d)) else ''}")
        return
    if a.command == "scan":
        if found := scan(a.files):
            say(f"epilogue\t{found if isinstance(found, str) else os.path.dirname(next(iter(found.values())))}")
        return
    if not a.game:
        ap.error("--game is needed")
    game = os.path.abspath(a.game)
    try:
        if a.command == "install":
            install(game, a.files, a.tweaks)
        elif a.command == "overlay":
            overlay(game, a.set)
        elif a.command == "uninstall":
            uninstall(game, a.restore_overlay)
        else:
            check(game)
    except (Problem, steam_overlay.Problem) as e:
        say(f"error: {e}")
        sys.exit(2 if isinstance(e, NoEpilogue) else 1)
    except PermissionError as e:
        sys.exit(say(f"error: No permission to change {e.filename}. Close the game, or start Setup as administrator.") or 1)
    except OSError as e:
        sys.exit(say(f"error: {e}") or 1)


if __name__ == "__main__":
    main()
