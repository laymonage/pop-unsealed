"""Hand tests: start the installed game (tools/install_pc.py install) right before one of the Epilogue's fights.

  python tools/test_fights.py [NUMBER]      (or double-click tools/test_fights.bat)
The game uses a save folder of its own, out/fight_saves/<fight>, with one save in it: the real saves are not touched. Load that save;
the Prince is moved to the fight a few seconds later. The saves come from out/pctest/fight_saves (copied once, see FIGHTS).
"""
import os, shutil, subprocess, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = r"D:\Games\Steam\steamapps\common\Prince of Persia"
EXE = "PrinceOfPersia_Launcher.exe"
SAVES = os.path.join(ROOT, "out", "pctest", "fight_saves")
FIGHTS = [  # name, folder, entity the Prince is moved to
    ("Warrior / Hunter, Water Tank (area 3)", "a3", "83fe8004"),
    ("Warrior / Hunter, Hammam (area 5)", "a5", "953a0001"),
    ("Warrior / Hunter, Tunnel (area 8)", "a8", "9a580a98"),
    ("Warrior / Hunter, Promenade (area 10)", "a10", "9a8e4720"),
    ("King, Ballroom (area 11)", "a11", "c31249ff"),
]


def environment(folder, entity):
    """A fresh copy of the save, and the variables for the loader."""
    docs = os.path.join(ROOT, "out", "fight_saves", folder)
    save = os.path.join(docs, "Prince of Persia", "Save")
    os.makedirs(save, exist_ok=True)
    for f in os.listdir(os.path.join(SAVES, folder)):
        shutil.copy2(os.path.join(SAVES, folder, f), save)
    return dict(os.environ, SteamAppId="19980", SteamGameId="19980", REPOP_TEST_DOCS=docs,
                REPOP_TEST_TELEPORT="5:@" + entity, REPOP_MANUAL_MENU="1")


def main():
    if not os.path.exists(os.path.join(GAME, "dinput8.dll")):
        sys.exit("The mod is not installed: python tools/install_pc.py install")
    choice = sys.argv[1] if len(sys.argv) > 1 else ""
    if not choice:
        print("Which fight?\n")
        for i, f in enumerate(FIGHTS, 1):
            print(f"  {i}  {f[0]}")
        choice = input("\nNumber: ").strip()
    if not choice.isdigit() or not 1 <= int(choice) <= len(FIGHTS):
        sys.exit("no such fight")
    name, folder, entity = FIGHTS[int(choice) - 1]
    print(f"\nStarting: {name}\nLoad the save in the list; the Prince is moved to the fight about 5 seconds later.")
    subprocess.Popen([os.path.join(GAME, EXE)], cwd=GAME, env=environment(folder, entity))


if __name__ == "__main__":
    main()
