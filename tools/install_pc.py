"""Install / remove the Epilogue mod in a PC game folder for manual play.

Usage: python tools/install_pc.py install|uninstall [--gog|--ubisoft] [--game DIR] [--data DIR] [--boot]
  install: copies out/build/pc/dinput8.dll and hard-links (or copies) the converted DLC forges from out/pc (or --data). The game starts
  normally; the Epilogue is in the main menu under "Bonus content". Refuses to overwrite files that are already there.
  Also copies the button icons (out/build/unsealed/buttons, tools/buttons.py) and out/build/pc/launcher/d3d9.dll into the game's Launcher folder (skips the launcher) and writes unsealed.ini (settings,
  template src/unsealed.ini) unless there is one.
  --boot (tests): also writes scimitar.ini ([PC] COMMANDLINE=/world:DLCWorld), which boots straight into the Epilogue. An
  existing scimitar.ini is renamed to scimitar.ini.unsealed_bak and restored on uninstall.
  uninstall: removes exactly those files (unsealed.ini only if it was not changed). Crash logs/dumps in <game>\\unsealed\\logs are left in place.
"""
import os, shutil, sys
import buttons, games
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = (sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else
        games.GOG if "--gog" in sys.argv else games.UBISOFT if "--ubisoft" in sys.argv else games.STEAM)
FORGES = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge", "DataPC_StreamedSounds_dlc.forge"] + [
    "DataPC_StreamedSounds%s_dlc.forge" % l for l in ("Eng", "Fre", "Ger", "Ita", "Spa")] + ["EKShadersPC_dlc.bin"]
INI, BAK = os.path.join(GAME, "scimitar.ini"), os.path.join(GAME, "scimitar.ini.unsealed_bak")
DATA = sys.argv[sys.argv.index("--data") + 1] if "--data" in sys.argv else os.path.join(ROOT, "out", "pc")
LAUNCHER = os.path.join("Launcher", "d3d9.dll")
SETTINGS, TEMPLATE = os.path.join(GAME, "unsealed.ini"), os.path.join(ROOT, "src", "unsealed.ini")
ICONS = os.path.join(GAME, "unsealed", "buttons")
BOOT = "[PC]\nCOMMANDLINE=/world:DLCWorld\n"


def install():
    targets = ["dinput8.dll", LAUNCHER] + FORGES
    clash = [f for f in targets if os.path.exists(os.path.join(GAME, f))]
    if clash: sys.exit("already present (uninstall first): %s" % clash)
    missing = [f for f in FORGES if not os.path.exists(os.path.join(DATA, f))]
    if missing: sys.exit("not converted yet (%s): %s" % (DATA, missing))
    shutil.copyfile(os.path.join(ROOT, "out", "build", "pc", "dinput8.dll"), os.path.join(GAME, "dinput8.dll"))
    shutil.copyfile(os.path.join(ROOT, "out", "build", "pc", "launcher", "d3d9.dll"), os.path.join(GAME, LAUNCHER))
    if not os.path.exists(SETTINGS): shutil.copyfile(TEMPLATE, SETTINGS)
    if os.path.isdir(buttons.DIR): shutil.copytree(buttons.DIR, ICONS, dirs_exist_ok=True)
    for f in FORGES:
        src, dst = os.path.join(DATA, f), os.path.join(GAME, f)
        try: os.link(src, dst)
        except OSError: shutil.copyfile(src, dst)
    if "--boot" in sys.argv:
        if os.path.exists(INI): os.rename(INI, BAK)
        open(INI, "w").write(BOOT)
    print("installed into", GAME)


def uninstall():
    if os.path.exists(INI) and open(INI, errors="replace").read() == BOOT: os.remove(INI); print("removed scimitar.ini")  # only ours
    if os.path.exists(SETTINGS) and open(SETTINGS, "rb").read() == open(TEMPLATE, "rb").read(): os.remove(SETTINGS); print("removed unsealed.ini")
    for f in ["dinput8.dll", LAUNCHER] + FORGES:
        p = os.path.join(GAME, f)
        if os.path.exists(p): os.remove(p); print("removed", f)
    for d, _, files in os.walk(buttons.DIR):  # our icons, not those of other packs or changed ones
        for f in files:
            src = os.path.join(d, f); p = os.path.join(ICONS, os.path.relpath(src, buttons.DIR))
            if os.path.exists(p) and open(p, "rb").read() == open(src, "rb").read(): os.remove(p)
    for d in [os.path.join(ICONS, d) for d in buttons.ICONS] + [ICONS, os.path.dirname(ICONS)]:
        if os.path.isdir(d) and not os.listdir(d): os.rmdir(d)
    if os.path.exists(BAK): os.rename(BAK, INI); print("restored scimitar.ini")


{"install": install, "uninstall": uninstall}[sys.argv[1]]()
