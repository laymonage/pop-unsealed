"""Install, repair or remove pop-unsealed in a game folder. The release's Setup.exe runs this; it also works from a checkout.

Usage: python tools/setup.py find
       python tools/setup.py install --game DIR --dlc PATH [--disc PATH]
       python tools/setup.py check|uninstall --game DIR

  --dlc   the Epilogue for Xbox 360: the downloaded package (one file without extension) or a folder, with the package or its files in it
  --disc  optional, for two whispers in the Ballroom: image of the 360 game's disc (.iso) or a folder with its files
  install also repairs and updates. The game's files are converted again only when they are missing, damaged or from another converter;
  then --dlc is needed. Settings (unsealed.ini) are kept.

Output: plain lines; "@ N text" is progress in percent. Exit code 0, or 1 after a line that starts with "error: ".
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
import stfs  # noqa: E402
import xiso  # noqa: E402

ROOT = os.path.dirname(TOOLS)
RELEASE = os.path.join(ROOT, "files")  # only in a release
BUILD = os.path.join(ROOT, "out", "build", "pc")
if os.path.isdir(RELEASE):
    OWN = {"dinput8.dll": os.path.join(RELEASE, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(RELEASE, "d3d9.dll")}
    TEMPLATE = os.path.join(RELEASE, "unsealed.ini")
else:
    OWN = {"dinput8.dll": os.path.join(BUILD, "dinput8.dll"), r"Launcher\d3d9.dll": os.path.join(BUILD, "launcher", "d3d9.dll")}
    TEMPLATE = os.path.join(ROOT, "src", "unsealed.ini")
EXPECTED = os.path.join(portdata.DIR, "expected.json")  # {file: sha256} of the converted files, with and without the disc
FFMPEG = os.path.join(ROOT, "ffmpeg" if os.path.isdir(RELEASE) else r"out\build\ffmpeg", "ffmpeg.exe")
LANGUAGES = ("Eng", "Fre", "Ger", "Ita", "Spa")
SHADERS = "EKShadersPC_dlc.bin"
CONVERTED = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge", "DataPC_StreamedSounds_dlc.forge"] + [
    f"DataPC_StreamedSounds{n}_dlc.forge" for n in LANGUAGES] + [SHADERS]
DISC_FILES = [f"Data360_StreamedSounds{n}.forge" for n in LANGUAGES]
MANIFEST, TEMP, SETTINGS = "unsealed_files.json", "unsealed_tmp", "unsealed.ini"
TITLE = 0x5553080C
GB = 1 << 30


class Problem(Exception):
    """Something the player can act on"""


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


def manifest(game):
    try:
        with open(os.path.join(game, MANIFEST), encoding="utf-8") as fh:
            m = json.load(fh)
        return m if isinstance(m.get("files"), dict) else {"files": {}}
    except (OSError, ValueError, AttributeError):
        return {"files": {}}


def own_files(game, m):
    """The files in the game folder that belong to the mod, also those of an installation without a list."""
    loader = os.path.join(game, "dinput8.dll")
    adopted = os.path.exists(loader) and is_loader(loader)
    out = []
    for f in [*OWN, *CONVERTED]:
        path = os.path.join(game, f)
        if os.path.exists(path) and (f in m["files"] or adopted or (f in OWN and is_loader(path))):
            out.append(f)
    return out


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


def get_dlc(path, out):
    """Put the DLC's files into the folder `out`, checked."""
    known = known_files()
    names = {n.lower(): n for n in known}
    if os.path.isdir(path):
        found, packages = {}, []
        for d, _, files in os.walk(path):
            for f in files:
                p = os.path.join(d, f)
                if f.lower() in names:
                    found.setdefault(names[f.lower()], p)
                elif os.path.getsize(p) > 1 << 20:
                    with open(p, "rb") as fh:
                        if fh.read(4) in (b"LIVE", b"PIRS", b"CON "):
                            packages.append(p)
        if set(found) == set(known):
            for n, p in found.items():
                if sha256(p) != known[n]:
                    raise Problem(f"{p} is damaged or from a different version of the DLC")
                shutil.copyfile(p, os.path.join(out, n))
            return
        for p in packages:
            try:
                if set(stfs.Package(p).files) >= set(known):
                    return get_dlc(p, out)
            except stfs.PackageError:
                continue
        raise Problem(f"The files of the Epilogue were not found in {path}")
    try:
        package = stfs.Package(path)
        if package.title_id != TITLE:
            raise Problem(f"This package is not for Prince of Persia: {package.name}")
        if not set(package.files) >= set(known):
            raise Problem(f"This package is not the Epilogue: {package.name}")
        for n in known:
            package.extract(package.files[n], os.path.join(out, n))
    except stfs.PackageError as e:
        raise Problem(f"{path}: {e}")
    for n, want in known.items():
        if sha256(os.path.join(out, n)) != want:
            raise Problem(f"{n} in the package is from a different version of the DLC")


def get_disc(path, out):
    if os.path.isdir(path):
        if not all(os.path.exists(os.path.join(path, f)) for f in DISC_FILES):
            raise Problem(f"The sound files of the Xbox 360 game were not found in {path}")
        return path
    try:
        disc = xiso.Disc(path)
        if not set(disc.files) >= set(DISC_FILES):
            raise Problem(f"{path} is not the disc of Prince of Persia")
        for f in DISC_FILES:
            disc.extract(f, os.path.join(out, f))
    except xiso.DiscError as e:
        raise Problem(f"{path}: {e}")
    return out


# ---------------------------------------------------------------- converting

def converter_id():
    """Changes with everything that can change the converted files."""
    h = hashlib.sha256()
    names = ["convert", "convert_handlers", "audio", "shaders", "objindex", "portdata", "datafile", "forge", "x360tex"]
    files = [os.path.join(TOOLS, n + ".py") for n in names] + [os.path.join(portdata.DIR, n) for n in sorted(os.listdir(portdata.DIR))
                                                                           if n != "expected.json"]
    for p in files + [FFMPEG] * os.path.exists(FFMPEG):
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


def convert(game, dlc, disc, tmp, log):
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
                       "--index", os.path.join(tmp, "index"), *(["--x360-dir", disc] if disc else [])], log, on_convert)
    progress(85, "Building shaders")
    run("shaders.py", ["build", "--dlc-dir", dlc, "--pc-dir", game, "--out", os.path.join(out, SHADERS)], log, lambda line: None)
    return out


def verify_result(hashes, disc):
    if not os.path.exists(EXPECTED):
        return
    with open(EXPECTED, encoding="utf-8") as fh:
        want = json.load(fh)["disc" if disc else "plain"]
    if wrong := [f for f in CONVERTED if hashes[f]["sha256"] != want[f]]:
        say("note: these files differ from the ones that were tested: " + ", ".join(wrong))


# ---------------------------------------------------------------- commands

def install(game, dlc, disc):
    check_game(game)
    check_not_running(game)
    m, ours = manifest(game), None
    ours = own_files(game, m)
    if os.path.exists(os.path.join(game, "dinput8.dll")) and "dinput8.dll" not in ours:
        raise Problem("There is already a dinput8.dll of another mod in the game folder. Remove that mod first.")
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
            if m.get("converter") == converter_id() and (m.get("disc") or not disc) and intact(game, m, CONVERTED):
                say("The converted files are complete, only the mod itself is renewed.")
                out, with_disc = None, m.get("disc", False)
            else:
                if not dlc:
                    raise Problem("The Xbox 360 package of the Epilogue is needed.")
                need = 5 * GB if disc else 4 * GB
                if shutil.disk_usage(game).free < need:
                    raise Problem(f"Not enough space on the game's drive: {need // GB} GB are needed while installing, 1.2 GB afterwards.")
                x360, disc_dir = os.path.join(tmp, "dlc"), os.path.join(tmp, "disc")
                os.makedirs(x360)
                os.makedirs(disc_dir)
                progress(3, "Unpacking the Epilogue")
                get_dlc(dlc, x360)
                if disc:
                    progress(8, "Reading the disc image")
                    disc = get_disc(disc, disc_dir)
                out, with_disc = convert(game, x360, disc, tmp, log), bool(disc)
                progress(94, "Checking the result")
                for f in CONVERTED:
                    p = os.path.join(out, f)
                    files[f] = {"size": os.path.getsize(p), "sha256": sha256(p)}
                verify_result(files, with_disc)
            progress(97, "Installing")
            place(game, tmp, out, files, with_disc, m)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    os.remove(log_path)  # kept only after a failure
    progress(100, "Done")


def place(game, tmp, out, files, with_disc, old):
    """Copies aside first, then renames: the loader comes last, so a stop half way leaves a game that starts."""
    ready = []
    for f, src in OWN.items():
        dst = os.path.join(game, f)
        if f != "dinput8.dll" and (not os.path.isdir(os.path.dirname(dst)) or os.path.exists(dst) and not is_loader(dst)):
            say(f"note: {f} is not installed, the Ubisoft launcher stays.")
            files.pop(f, None)
            continue
        new = os.path.join(tmp, os.path.basename(f))
        shutil.copyfile(src, new)
        files[f] = {"size": os.path.getsize(new), "sha256": sha256(new)}
        ready.append((new, dst))
    if out:
        ready += [(os.path.join(out, f), os.path.join(game, f)) for f in CONVERTED]
    ready.sort(key=lambda r: r[1].endswith("dinput8.dll"))
    settings = os.path.join(game, SETTINGS)
    template = old.get("settings")
    if not os.path.exists(settings) or sha256(settings) == template:  # never touched by the player
        shutil.copyfile(TEMPLATE, settings)
        template = sha256(settings)
    listing = os.path.join(tmp, MANIFEST)
    with open(listing, "w", encoding="utf-8") as fh:
        json.dump({"converter": converter_id() if out else old["converter"], "disc": with_disc, "settings": template, "files": files}, fh,
                  indent=1)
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


def uninstall(game):
    check_game(game)
    check_not_running(game)
    m = manifest(game)
    ours = own_files(game, m)
    if not ours and not m["files"]:
        raise Problem("The mod is not installed.")
    for f in sorted(ours, key=lambda f: f != "dinput8.dll"):  # the loader first: without it the rest does nothing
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
    ap.add_argument("command", choices=("find", "install", "check", "uninstall"))
    ap.add_argument("--game")
    ap.add_argument("--dlc")
    ap.add_argument("--disc")
    a = ap.parse_args()
    sys.stdout.reconfigure(encoding="utf-8")
    if a.command == "find":
        for store, d in (("Steam", games.STEAM), ("GOG", games.GOG)):
            if d and os.path.exists(os.path.join(d, "DataPC.forge")):
                say(f"{store}\t{os.path.normpath(d)}\t{'installed' if own_files(d, manifest(d)) else ''}")
        return
    if not a.game:
        ap.error("--game is needed")
    game = os.path.abspath(a.game)
    try:
        if a.command == "install":
            install(game, a.dlc, a.disc)
        else:
            {"check": check, "uninstall": uninstall}[a.command](game)
    except Problem as e:
        sys.exit(say(f"error: {e}") or 1)
    except PermissionError as e:
        sys.exit(say(f"error: No permission to change {e.filename}. Close the game, or start Setup as administrator.") or 1)
    except OSError as e:
        sys.exit(say(f"error: {e}") or 1)


if __name__ == "__main__":
    main()
