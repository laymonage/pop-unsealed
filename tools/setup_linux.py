"""Linux and Steam Deck: opens Setup.exe with the Proton version and in the prefix that Steam uses for the game. Started by "setup.sh" of the release.

Usage: python3 tools/setup_linux.py [GAME_DIR]

Without it Setup.exe has to be added to Steam as a game of its own, which gives it a prefix of its own too. Setup itself needs Wine: the Epilogue's shaders are
built with Microsoft's compiler, a Windows DLL.
Only for the Steam version. The game must have been started once: that is when Steam makes the prefix and writes down there which Proton it used.
"""
import os
import re
import subprocess
import sys

import games
import setup
from steam_overlay_linux import tell

BY_HAND = "Or add Setup.exe to Steam as a non-Steam game and start it there."


def read(*path):
    try:
        with open(os.path.join(*path), encoding="utf-8", errors="replace") as fh:
            return fh.read()
    except OSError:
        return ""


def proton_of(prefix):
    """Folder of the Proton that this prefix was last used with. config_info: its version, then paths of files in it, one per line"""
    for line in read(prefix, "config_info").splitlines():
        m = re.match(r"(/.+)/(?:files|dist)/", line)
        if m and os.path.isfile(os.path.join(m[1], "proton")):
            return m[1]


def runtime_of(proton, home):
    """The command in front of Proton: Steam runs it in a container with the libraries it was built for ("Steam Linux Runtime"), another download of Steam.
    [] if this Proton wants none or it is not there; then the system's own libraries have to do."""
    app = re.search(r'"require_tool_appid"\s+"(\d+)"', read(proton, "toolmanifest.vdf"))
    for library in games._libraries(home) if app else []:
        folder = re.search(r'"installdir"\s+"([^"]+)"', read(library, "steamapps", f"appmanifest_{app[1]}.acf"))
        entry = folder and os.path.join(library, "steamapps", "common", folder[1], "_v2-entry-point")
        if entry and os.path.isfile(entry):
            return [entry, "--verb=waitforexitandrun", "--"]
    return []


def command(game):
    """-> (command line, environment)"""
    home = games.steam_home(game)
    library = os.path.realpath(os.path.join(os.path.realpath(game), "..", "..", ".."))
    prefix = os.path.join(library, "steamapps", "compatdata", games.STEAM_APP)
    if not home or not os.path.isdir(os.path.join(prefix, "pfx")):
        raise setup.Problem(f"Start Prince of Persia from Steam once and close it again, then start {setup.LINUX_SETUP} again: Steam prepares the game for "
                            f"Proton at its first start.\n\n{BY_HAND}")
    proton = proton_of(prefix)
    if not proton:
        raise setup.Problem("The Proton version that Steam uses for the game was not found. Start the game from Steam once and close it again, then start "
                            f"{setup.LINUX_SETUP} again.\n\n{BY_HAND}")
    env = dict(os.environ, STEAM_COMPAT_DATA_PATH=prefix, STEAM_COMPAT_CLIENT_INSTALL_PATH=home, STEAM_COMPAT_INSTALL_PATH=game,
               STEAM_COMPAT_LIBRARY_PATHS=library, STEAM_COMPAT_MOUNTS=setup.ROOT,  # what the container has to show, besides the home folder
               UNSEALED_STEAM_DIR="Z:" + game.replace("/", "\\"))  # for games.py in Setup
    # Proton's help for controllers (Xalia) puts a frame around a part of the window, which stays on top of other windows
    env.setdefault("PROTON_USE_XALIA", "0")
    return [*runtime_of(proton, home), os.path.join(proton, "proton"), "waitforexitandrun", os.path.join(setup.ROOT, "Setup.exe")], env


def main():
    game = sys.argv[1] if len(sys.argv) > 1 else games.STEAM
    try:
        if not game:
            raise setup.Problem("The Steam version of Prince of Persia (2008) was not found. If it is installed, start this in a terminal with the game's folder:\n\n"
                                f"./{setup.LINUX_SETUP} \"/path/to/steamapps/common/Prince of Persia\"\n\n{BY_HAND}")
        cmd, env = command(os.path.realpath(game))
        print("Starting Setup, this can take a moment:", *cmd, flush=True)
        code = subprocess.run(cmd, env=env).returncode
        if code:
            raise setup.Problem(f"Setup could not be started with Proton, or it ended with an error (code {code}).\n\n{BY_HAND}")
        return 0
    except (setup.Problem, OSError) as e:
        tell(str(e), error=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
