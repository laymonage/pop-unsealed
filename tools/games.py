"""Finds the PC game. UNSEALED_STEAM_DIR and UNSEALED_GOG_DIR override what the stores' registry entries say.

Usage: python tools/games.py     (prints what it finds)
"""
from __future__ import annotations

import ctypes
import glob
import json
import os
import re
import winreg

STEAM_APP, GOG_GAME = "19980", "1207659109"


def _reg(root, key, name):
    try:
        with winreg.OpenKey(root, key, 0, winreg.KEY_READ | winreg.KEY_WOW64_32KEY) as k:
            return winreg.QueryValueEx(k, name)[0]
    except OSError:
        return None


def on_wine():
    return hasattr(ctypes.WinDLL("ntdll"), "wine_get_version")


def _linux(*paths):
    """Those of the paths that are in a home folder of the Linux system that Wine or Proton runs on (Steam Deck). Wine shows its files as drive Z:,
    the registry knows nothing of the games there."""
    if not on_wine():
        return []
    return [d for user in (r"Z:\home\*", r"Z:\var\home\*") for p in paths for d in glob.glob(os.path.join(user, p))]


def _linux_path(p):
    return "Z:" + p.replace("/", "\\")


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


def steam_home():
    return _reg(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam", "SteamPath") or _reg(
        winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Valve\Steam", "InstallPath")


def _steam():
    libraries = []
    for home in [steam_home(), *_linux(r".local\share\Steam", r".steam\steam", r".var\app\com.valvesoftware.Steam\.local\share\Steam")]:
        if not home:
            continue
        libraries.append(home)
        try:
            with open(os.path.join(home, "steamapps", "libraryfolders.vdf"), encoding="utf-8") as fh:
                paths = re.findall(r'"path"\s+"([^"]+)"', fh.read())
        except OSError:
            continue
        libraries += [_linux_path(p) if p.startswith("/") else p.replace("\\\\", "\\") for p in paths]
    for lib in libraries:
        try:
            with open(os.path.join(lib, "steamapps", f"appmanifest_{STEAM_APP}.acf"), encoding="utf-8") as fh:
                folder = re.search(r'"installdir"\s+"([^"]+)"', fh.read())
        except OSError:
            continue
        if folder:
            return os.path.normpath(os.path.join(lib, "steamapps", "common", folder[1]))


def _gog():
    return _reg(winreg.HKEY_LOCAL_MACHINE, rf"SOFTWARE\GOG.com\Games\{GOG_GAME}", "path")


# "" when the game is not there, so that modules can build paths from it when they are imported
STEAM = os.environ.get("UNSEALED_STEAM_DIR") or _steam() or ""
GOG = os.environ.get("UNSEALED_GOG_DIR") or _gog() or _heroic() or ""
ANY = GOG or STEAM

if __name__ == "__main__":
    print("Steam:", STEAM or "not found")
    print("GOG:  ", GOG or "not found")
