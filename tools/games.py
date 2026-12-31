"""Finds the PC game. UNSEALED_STEAM_DIR, UNSEALED_GOG_DIR, and UNSEALED_UBISOFT_DIR override what the stores' registry
entries say.

Usage: python tools/games.py     (prints what it finds)
"""
from __future__ import annotations

import ctypes
import glob
import json
import os
import re

try:
    import winreg
except ImportError:  # Linux: tools/steam_overlay_linux.py
    winreg = None

STEAM_APP, GOG_GAME, UBISOFT_GAME = "19980", "1207659109", "277"


def _reg(root, key, name):
    if not winreg:
        return None
    try:
        with winreg.OpenKey(getattr(winreg, root), key, 0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as k:
            return winreg.QueryValueEx(k, name)[0]
    except OSError:
        return None


def on_wine():
    return winreg is not None and hasattr(ctypes.WinDLL("ntdll"), "wine_get_version")


def _linux(*paths):
    """Those of the paths that are in a home folder of the Linux system that Wine or Proton runs on (Steam Deck). Wine shows its files as drive Z:,
    the registry knows nothing of the games there. In Linux itself: the same in the own home folder."""
    if not winreg:
        return [d for p in paths if os.path.exists(d := os.path.join(os.path.expanduser("~"), p.replace("\\", "/")))]
    if not on_wine():
        return []
    return [d for user in (r"Z:\home\*", r"Z:\var\home\*") for p in paths for d in glob.glob(os.path.join(user, p))]


def _linux_path(p):
    return "Z:" + p.replace("/", "\\") if winreg else p


def _heroic():
    """GOG game installed with the Heroic launcher"""
    for f in _linux(r".config\heroic\gog_store\installed.json", r".var\app\com.heroicgameslauncher.hgl\config\heroic\gog_store\installed.json"):
        try:
            with open(f, encoding="utf-8") as fh:
                for g in json.load(fh)["installed"]:
                    if g["appName"] == GOG_GAME:
                        return _linux_path(g["install_path"])
        except (OSError, ValueError, KeyError, TypeError):
            pass


# .steam/steam is a link to wherever Steam is; the others are the usual place, Flatpak's and Snap's
STEAM_ON_LINUX = (r".local\share\Steam", r".steam\steam", r".var\app\com.valvesoftware.Steam\.local\share\Steam",
                  r"snap\steam\common\.local\share\Steam")
APPINFO = os.path.join("appcache", "appinfo")  # Steam's data of all games


def _libraries(home):
    """[folder] with a steamapps folder that this Steam uses, its own first"""
    try:
        with open(os.path.join(home, "steamapps", "libraryfolders.vdf"), encoding="utf-8") as fh:
            paths = re.findall(r'"path"\s+"([^"]+)"', fh.read())
    except OSError:
        paths = []
    return [home] + [_linux_path(p) if p.startswith("/") else p.replace("\\\\", "\\") for p in paths]


def steam_home(game=None):
    """Steam's folder. Linux: there may be several, also old ones that nobody uses; with a game folder the one that this game belongs to."""
    if winreg:
        return _reg("HKEY_CURRENT_USER", r"Software\Valve\Steam", "SteamPath") or _reg("HKEY_LOCAL_MACHINE", r"SOFTWARE\Valve\Steam", "InstallPath")
    homes = list(dict.fromkeys(map(os.path.realpath, _linux(*STEAM_ON_LINUX))))
    if game:
        library = os.path.realpath(os.path.join(os.path.realpath(game), "..", "..", ".."))
        if os.path.isdir(os.path.join(library, APPINFO)):  # the game is in Steam's own folder, wherever that is
            return library
        homes = [h for h in homes if library in map(os.path.realpath, _libraries(h))]

    def used(home):
        try:
            return os.path.getmtime(os.path.join(home, APPINFO))
        except OSError:
            return 0

    return max(homes, key=used, default=None)  # a library that two of them use: the one that ran last


def _steam():
    for home in [steam_home(), *_linux(*STEAM_ON_LINUX)]:
        for lib in _libraries(home) if home else []:
            try:
                with open(os.path.join(lib, "steamapps", f"appmanifest_{STEAM_APP}.acf"), encoding="utf-8") as fh:
                    folder = re.search(r'"installdir"\s+"([^"]+)"', fh.read())
            except OSError:
                continue
            if folder and os.path.isdir(game := os.path.normpath(os.path.join(lib, "steamapps", "common", folder[1]))):
                return game


def _gog():
    return _reg("HKEY_LOCAL_MACHINE", rf"SOFTWARE\GOG.com\Games\{GOG_GAME}", "path")


def _ubisoft():
    """Ubisoft Connect; it writes the folder with slashes and one at the end"""
    folder = _reg("HKEY_LOCAL_MACHINE", rf"SOFTWARE\Ubisoft\Launcher\Installs\{UBISOFT_GAME}", "InstallDir")
    return folder and os.path.normpath(folder)


# "" when the game is not there, so that modules can build paths from it when they are imported
STEAM = os.environ.get("UNSEALED_STEAM_DIR") or _steam() or ""
GOG = os.environ.get("UNSEALED_GOG_DIR") or _gog() or _heroic() or ""
UBISOFT = os.environ.get("UNSEALED_UBISOFT_DIR") or _ubisoft() or ""
ANY = GOG or STEAM or UBISOFT

if __name__ == "__main__":
    print("Steam:  ", STEAM or "not found")
    print("GOG:    ", GOG or "not found")
    print("Ubisoft:", UBISOFT or "not found")
