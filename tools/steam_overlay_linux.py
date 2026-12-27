"""Linux and Steam Deck: allow Steam's overlay for the game, or undo that, with a few dialogs. Started by "Fix Steam overlay.sh" of the release.

Usage: python3 tools/steam_overlay_linux.py [GAME_DIR]

Setup cannot do it there: it is started from Steam, so it ends when Steam does, and the change needs Steam closed (tools/steam_overlay.py). This runs with the
Linux system's own Python, on the real files instead of Wine's view of them, and calls the same code as Setup's button on Windows (setup.overlay).
The dialogs are KDE's (the Steam Deck has them) or GNOME's; without either it asks in the terminal.
"""
import contextlib
import io
import os
import shutil
import subprocess
import sys

import games
import setup
import steam_overlay

TITLE = "pop-unsealed"
CLOSE = "Steam is running. Close it with Steam > Exit (closing its window is not enough), wait until it is gone, then choose Continue."
# The same words as in Setup (Overlay() in src/setup/setup.cpp)
ALLOW = ("Steam disables its overlay for this game. Setting Overlay=1 in unsealed.ini allows the game to call the overlay on its own.\n\n"
         "It works with the keyboard, but it might not work with the Steam button on a Steam Controller or in Big Picture mode. The script can fix this by "
         "changing the game's entry in Steam's local data to let Steam run the overlay as normal.\n\n"
         "This change can be undone by Steam when it updates its data or by you from here. You can reapply the fix afterwards.\n\nApply the fix now?")
RESTORE = ("The fix is applied: Steam runs its overlay for this game as normal. Keep Overlay=1 in unsealed.ini, else the controls stop working after the overlay "
           "closes.\n\nUndo the fix now?")


def ask(text, yes, no="Cancel"):
    if shutil.which("kdialog"):
        cmd = ["kdialog", "--title", TITLE, "--yes-label", yes, "--no-label", no, "--yesno", text]
    elif shutil.which("zenity"):
        cmd = ["zenity", "--question", "--no-markup", "--title", TITLE, "--ok-label", yes, "--cancel-label", no, "--text", text]
    else:
        try:
            return input(f"\n{text}\n\nEnter = {yes}, n = {no}: ").strip().lower() not in ("n", "no")
        except EOFError:
            return False
    return subprocess.run(cmd, stderr=subprocess.DEVNULL).returncode == 0


def tell(text, error=False):
    print(text)
    if shutil.which("kdialog"):
        subprocess.run(["kdialog", "--title", TITLE, "--error" if error else "--msgbox", text], stderr=subprocess.DEVNULL)
    elif shutil.which("zenity"):
        subprocess.run(["zenity", "--error" if error else "--info", "--no-markup", "--title", TITLE, "--text", text], stderr=subprocess.DEVNULL)


def main():
    game = sys.argv[1] if len(sys.argv) > 1 else games.STEAM
    try:
        if not game:
            raise setup.Problem("The Steam version of Prince of Persia (2008) was not found. If it is installed, start this in a terminal with the game's folder:\n\n"
                                f"\"./{setup.LINUX_FIX}\" \"/path/to/steamapps/common/Prince of Persia\"")
        game = os.path.abspath(game)
        while steam_overlay.running():
            if not ask(CLOSE, "Continue"):
                return 1
        allowed = steam_overlay.Entry(game).allowed
        if not ask(RESTORE if allowed else ALLOW, "Undo" if allowed else "Apply"):
            return 1
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            setup.overlay(game, "restore" if allowed else "allow")
        tell(out.getvalue().strip())
        return 0
    except (setup.Problem, steam_overlay.Problem, OSError) as e:
        tell(str(e), error=True)
        return 1


if __name__ == "__main__":
    sys.exit(main())
