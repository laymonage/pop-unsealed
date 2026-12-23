"""Install / remove the Epilogue mod in a PC game folder for manual play.

Usage: python tools/install_pc.py install|uninstall [--gog] [--game DIR] [--boot]
  install: copies out/build/pc/dinput8.dll and hard-links (or copies) the converted DLC forges from out/pc. The game starts
  normally; the Epilogue is in the main menu under "Bonus content". Refuses to overwrite files that are already there.
  Also copies out/build/pc/launcher/d3d9.dll into the game's Launcher folder (skips the launcher) and writes repop.ini (settings,
  template src_pc/repop.ini) unless there is one.
  --boot (tests): also writes scimitar.ini ([PC] COMMANDLINE=/world:DLCWorld), which boots straight into the Epilogue. An
  existing scimitar.ini is renamed to scimitar.ini.repop_bak and restored on uninstall.
  uninstall: removes exactly those files (repop.ini only if it was not changed). Crash logs/dumps in <game>\\repop_logs are left in place.
"""
import os, shutil, sys
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GAME = (sys.argv[sys.argv.index("--game") + 1] if "--game" in sys.argv else
        r"D:\Games\Non-Steam\Prince of Persia" if "--gog" in sys.argv else r"D:\Games\Steam\steamapps\common\Prince of Persia")
FORGES = ["DataPC_DLCWorld.forge", "DataPC_DLCWorld_Ext.forge", "DataPC_lod_dlc.forge", "DataPC_StreamedSounds_dlc.forge"] + [
    "DataPC_StreamedSounds%s_dlc.forge" % l for l in ("Eng", "Fre", "Ger", "Ita", "Spa")] + ["EKShadersPC_dlc.bin"]
INI, BAK = os.path.join(GAME, "scimitar.ini"), os.path.join(GAME, "scimitar.ini.repop_bak")
LAUNCHER = os.path.join("Launcher", "d3d9.dll")
SETTINGS, TEMPLATE = os.path.join(GAME, "repop.ini"), os.path.join(ROOT, "src_pc", "repop.ini")
BOOT = "[PC]\nCOMMANDLINE=/world:DLCWorld\n"


def install():
    targets = ["dinput8.dll", LAUNCHER] + FORGES
    clash = [f for f in targets if os.path.exists(os.path.join(GAME, f))]
    if clash: sys.exit("already present (uninstall first): %s" % clash)
    shutil.copyfile(os.path.join(ROOT, "out", "build", "pc", "dinput8.dll"), os.path.join(GAME, "dinput8.dll"))
    shutil.copyfile(os.path.join(ROOT, "out", "build", "pc", "launcher", "d3d9.dll"), os.path.join(GAME, LAUNCHER))
    if not os.path.exists(SETTINGS): shutil.copyfile(TEMPLATE, SETTINGS)
    for f in FORGES:
        src, dst = os.path.join(ROOT, "out", "pc", f), os.path.join(GAME, f)
        try: os.link(src, dst)
        except OSError: shutil.copyfile(src, dst)
    if "--boot" in sys.argv:
        if os.path.exists(INI): os.rename(INI, BAK)
        open(INI, "w").write(BOOT)
    print("installed into", GAME)


def uninstall():
    if os.path.exists(INI) and open(INI, errors="replace").read() == BOOT: os.remove(INI); print("removed scimitar.ini")  # only ours
    if os.path.exists(SETTINGS) and open(SETTINGS, "rb").read() == open(TEMPLATE, "rb").read(): os.remove(SETTINGS); print("removed repop.ini")
    for f in ["dinput8.dll", LAUNCHER] + FORGES:
        p = os.path.join(GAME, f)
        if os.path.exists(p): os.remove(p); print("removed", f)
    if os.path.exists(BAK): os.rename(BAK, INI); print("restored scimitar.ini")


{"install": install, "uninstall": uninstall}[sys.argv[1]]()
