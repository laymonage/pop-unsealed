"""Pack the release: a folder and a zip that run without Python, compilers or ffmpeg on the player's computer.

Usage: python tools/build_release.py [--version V]              -> out/release/pop-unsealed-V/ and .zip, ffmpeg-source.tar
       python tools/build_release.py expected GAME_DIR
           writes data/expected.json: SHA-256 of the converted files in a game folder, installed by this setup.py and tried in the game;
           once with the Epilogue for Xbox 360 and once with the one for PS3

Before: tools\\build_pc.bat, tools/ffmpeg/build.sh (-> out/build/ffmpeg), tools/sfx_gaps.py, tools/buttons.py and once python tools/shaders.py (builds fxhost.exe).
Python itself is copied from the installation that runs this script; only the parts that the converter needs.
"""
import argparse
import json
import os
import py_compile
import re
import shutil
import sys
import tempfile
import zipfile

import buttons
import portdata
import setup
import shaders

ROOT = setup.ROOT
BUILD = os.path.join(ROOT, "out", "build")
SCRIPTS = ["setup", "steam_overlay", "steam_overlay_linux", "setup_linux", "games", "portdata", "stfs", "convert", "convert_handlers", "audio", "shaders", "objindex", "datafile", "forge",
           "lzo2a", "x360tex", "ps3", "ps3pkg", "ubi_ima"]
NO_LIB = {"test", "idlelib", "tkinter", "turtledemo", "ensurepip", "site-packages", "pydoc_data", "venv", "lib2to3", "__pycache__", "msilib",
          "sqlite3", "curses", "dbm", "unittest", "wsgiref", "_pyrepl"}
EXTENSIONS = ["_ctypes.pyd", "libffi-8.dll", "_lzma.pyd", "_bz2.pyd", "_multiprocessing.pyd", "_queue.pyd", "_socket.pyd", "select.pyd",
              "_overlapped.pyd"]

REPOSITORY = "https://github.com/laymonage/pop-unsealed/blob/main/"

ASSETS = """Copy these into this folder, then start Setup.exe:

- The Epilogue for Xbox 360 or PS3: the downloaded package (one large file; the Xbox 360's has a long name and no extension, the PS3's
  ends with .pkg), or the files from it. Folders around it do not matter.

Without the Epilogue, choose "Improvements only" in Setup.
"""


def python(out):
    base = sys.base_prefix
    os.makedirs(out)
    dll = "python%d%d" % sys.version_info[:2]
    for f in ("python.exe", "python3.dll", dll + ".dll", "vcruntime140.dll", "vcruntime140_1.dll", "LICENSE.txt"):
        shutil.copyfile(os.path.join(base, f), os.path.join(out, f))
    for f in EXTENSIONS:
        shutil.copyfile(os.path.join(base, "DLLs", f), os.path.join(out, f))
    lib = os.path.join(base, "Lib")
    # a new name for each: a virus scanner may still have the one before open
    with (tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp_dir,
          zipfile.ZipFile(os.path.join(out, dll + ".zip"), "w", zipfile.ZIP_DEFLATED) as z):
        for d, dirs, files in os.walk(lib):
            dirs[:] = sorted(x for x in dirs if x not in NO_LIB)
            for f in sorted(files):
                if f.endswith(".py"):
                    rel = os.path.relpath(os.path.join(d, f), lib)
                    tmp = os.path.join(tmp_dir, f"{len(z.filelist)}.pyc")
                    py_compile.compile(os.path.join(d, f), tmp, "<python>/" + rel.replace("\\", "/"), doraise=True, optimize=0,
                                       invalidation_mode=py_compile.PycInvalidationMode.UNCHECKED_HASH)
                    z.write(tmp, rel + "c")
    # with this file Python ignores the registry, environment variables and any other installation
    with open(os.path.join(out, dll + "._pth"), "w") as fh:
        fh.write(f"{dll}.zip\n.\n..\\tools\n")


def copy(src, *dst):
    path = os.path.join(*dst)
    os.makedirs(os.path.dirname(path), exist_ok=True)
    shutil.copyfile(src, path)


def readme(out):
    """The copy in the zip: links to files that are only in the repository lead there"""
    with open(os.path.join(ROOT, "README.md"), encoding="utf-8") as fh:
        text = fh.read().replace("](LICENSE)", "](LICENSE.txt)")
    text = re.sub(r"\]\((?!https?:|#)([^)]+)\)", lambda m: m[0] if os.path.exists(os.path.join(out, m[1])) else f"]({REPOSITORY}{m[1]})", text)
    with open(os.path.join(out, "README.md"), "w", encoding="utf-8", newline="\r\n") as fh:
        fh.write(text)


def pack(out):
    """The zip, with the right to run the script for Linux: Windows has no such thing for shutil.make_archive to copy"""
    with zipfile.ZipFile(out + ".zip", "w", zipfile.ZIP_DEFLATED) as z:
        for d, dirs, files in os.walk(out):
            dirs.sort()
            for f in [""] + sorted(files):  # "": the folder itself
                path = os.path.join(d, f)
                info = zipfile.ZipInfo.from_file(path, os.path.relpath(path, os.path.dirname(out)))
                info.create_system = 3  # Unix: only then are the rights looked at
                info.external_attr = (0o40755 if not f else 0o100755 if f.endswith(".sh") else 0o100644) << 16 | (0 if f else 0x10)
                info.compress_type = zipfile.ZIP_DEFLATED if f else zipfile.ZIP_STORED
                if f:
                    with open(path, "rb") as fh:
                        z.writestr(info, fh.read())
                else:
                    z.writestr(info, b"")
    return out + ".zip"


def build(version):
    name = "pop-unsealed-" + version
    out = os.path.join(ROOT, "out", "release", name)
    shutil.rmtree(out, ignore_errors=True)
    os.makedirs(out)
    python(os.path.join(out, "python"))
    for s in SCRIPTS:
        copy(os.path.join(ROOT, "tools", s + ".py"), out, "tools", s + ".py")
    for dll in ("lzo2a.dll", "ubi_ima.dll"):
        copy(os.path.join(ROOT, "tools", "native", dll), out, "tools", "native", dll)
    copy(shaders.HOST_EXE, out, "out", "build", "fxhost", "fxhost.exe")
    for f in os.listdir(portdata.DIR):
        if f == "tu_functions.tsv": continue  # for developers
        copy(os.path.join(portdata.DIR, f), out, "data", f)
    copy(os.path.join(BUILD, "pc", "dinput8.dll"), out, "files", "dinput8.dll")
    copy(os.path.join(BUILD, "pc", "launcher", "d3d9.dll"), out, "files", "Launcher", "d3d9.dll")
    copy(os.path.join(ROOT, "src", "unsealed.ini"), out, "files", "unsealed.ini")
    with open(os.path.join(out, "tools", "version.txt"), "w") as fh:
        fh.write(version + "\n")
    with open(os.path.join(BUILD, "pc", "dinput8.dll"), "rb") as fh:
        if f"pop-unsealed {version} log".encode() not in fh.read():
            print(f"warning: dinput8.dll was not built as {version} (set UNSEALED_VERSION before tools\\build_pc.bat), unsealed.log will show another version")
    if os.path.exists(portdata.SFX_GAPS):
        copy(portdata.SFX_GAPS, out, "data", "sfx-gaps.zip")
    else:
        print("warning: no sfx-gaps.zip (tools/sfx_gaps.py), two whispers in the Ballroom (and three clash sounds from PS3 files) will be silent")
    if os.path.isdir(buttons.DIR):
        for d in buttons.ICONS:
            shutil.copytree(os.path.join(buttons.DIR, d), os.path.join(out, "files", setup.ICONS, d))
    else:
        print("warning: no button icons (tools/buttons.py), ButtonIcons=PlayStation and Xbox, and ButtonPrompts will do nothing")
    copy(os.path.join(BUILD, "pc", "setup", "Setup.exe"), out, "Setup.exe")
    for f in (setup.LINUX_SETUP, setup.LINUX_FIX):
        copy(os.path.join(ROOT, "src", "setup", f), out, f)
    copy(os.path.join(ROOT, "LICENSE"), out, "LICENSE.txt")
    for f in ("THIRD-PARTY.md", "LICENSE-EXCEPTION.md"):
        copy(os.path.join(ROOT, f), out, f)
    readme(out)
    for f in ("ffmpeg", "libvorbis", "libogg", "mingw-w64-runtime"):
        copy(os.path.join(BUILD, "ffmpeg", f + "-LICENSE.txt"), out, "ffmpeg", f + "-LICENSE.txt")
    copy(os.path.join(BUILD, "ffmpeg", "ffmpeg.exe"), out, "ffmpeg", "ffmpeg.exe")
    # ffmpeg's license wants its source offered in the same place as the program: a second download of the release
    copy(os.path.join(BUILD, "ffmpeg", "ffmpeg-source.tar"), os.path.dirname(out), "ffmpeg-source.tar")
    os.makedirs(os.path.join(out, "assets"))
    with open(os.path.join(out, "assets", "Put your Epilogue files here.txt"), "w", newline="\r\n") as fh:
        fh.write(ASSETS)
    path = pack(out)
    size = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(out) for f in fs)
    print("%s: %.1f MB, unpacked %.1f MB" % (path, os.path.getsize(path) / 1e6, size / 1e6))


def expected(game):
    m = setup.manifest(game)
    if m.get("converter") != setup.converter_id():
        sys.exit(f"installed by converter {m.get('converter')}, this is {setup.converter_id()}: run tools/setup.py install first")
    if not os.path.exists(portdata.SFX_GAPS) or not os.path.exists(setup.FFMPEG):
        sys.exit("sfx-gaps.zip or our ffmpeg is missing, the result would not be that of a release")
    if not setup.intact(game, m, setup.CONVERTED):
        sys.exit("the converted files in this folder are not those that Setup installed")
    with open(setup.EXPECTED, encoding="utf-8") as fh:
        old = json.load(fh)
    data = old if old["converter"] == m["converter"] else {"converter": m["converter"]}  # the other console's stay if they are of this converter
    platform = m.get("epilogue", "x360")
    data[setup.EXPECTED_KEYS[platform]] = {f: m["files"][f]["sha256"] for f in setup.CONVERTED}
    with open(setup.EXPECTED, "w", newline="\n") as fh:
        json.dump(data, fh, indent=1)
        fh.write("\n")
    print("wrote", setup.EXPECTED, "for the Epilogue of", platform)


if __name__ == "__main__":
    if sys.argv[1:2] == ["expected"] and len(sys.argv) == 3:
        expected(sys.argv[2])
    else:
        ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
        ap.add_argument("--version", default=os.environ.get("UNSEALED_VERSION", "dev"))
        build(ap.parse_args().version)
