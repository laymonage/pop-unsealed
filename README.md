<div align="center">

![Prince of Persia](https://cdn2.steamgriddb.com/logo/b6aef86083b784fdf8a5418bb69d66a1.png)
![Unsealed](.github/assets/unsealed.png)

</div>

<p align="center"><i>Ahriman got out in 2008, but Ubisoft sealed him away again from PC gamers. We broke the seal. Sorry, Elika.</i></p>

---

Play the **Epilogue** of Prince of Persia (2008) on PC. The DLC came out only for Xbox 360 and PlayStation 3; this mod converts the files of the Xbox 360 version and
adds the code that the PC game lacks. It also has a few improvements for the main game, which work without the Epilogue too.

> **Before 1.0:** expect a bug here and there, and keep a copy of your saved games.

**The game and the Epilogue are not included.** You need the PC game (Steam or GOG) and your own copy of the Epilogue for Xbox 360. This is a fan project, not connected
with or endorsed by Ubisoft.

## What you get

* The whole Epilogue: story, fights, enemies, traps, the new power plate, music and voices, in the main menu under **Bonus content**, as on the Xbox 360.
* Your main game and its saves stay as they are; you can switch between the two games in the menu.
* Extras for both games:
  * skip cutscenes by holding the jump button
  * start without the launcher window, and without the logo
  * fullscreen, borderless or windowed

## Install

1. Download the zip file from the [releases page](https://github.com/laymonage/pop-unsealed/releases) and **unpack all of it**.
2. Copy the Epilogue for Xbox 360 into the `assets` folder next to `Setup.exe`: the package (~650 MB file) or the files from it. Folders around it do not matter.
   * Title ID: `5553080C`
   * File name (content ID): `CFDE1CB059F4655442FB4E8A7317144EFCAF7F9F55`
   * SHA-1 of the file: `A56D0A58FA47D03452003BEBB96DEC585EF71DB9`
3. Start `Setup.exe`, check the game's folder, leave **Epilogue and improvements** selected and choose **Install or repair**. It takes a few minutes and needs 4 GB of
   free space while it works, 1.2 GB afterwards.
4. Start the game as usual: **Bonus content**, then **Epilogue**.

Windows may warn about `Setup.exe` because it is not signed. If the game is in a folder that needs administrator rights, start Setup as administrator.

The Epilogue's shaders need a file of Microsoft's DirectX 9 (`d3dx9_39.dll`). If neither the game nor Windows has it, Setup downloads it from Microsoft (1.4 MB); it uses
the internet for nothing else.

**Only the improvements, without the Epilogue:** select **Improvements only** in Setup; no Xbox 360 files are needed. The Epilogue can be added later the same way. By
hand: copy everything in the folder `files` into the game's folder. This replaces an `unsealed.ini` that is already there.

**Update or repair:** run the new Setup the same way; it selects what you have installed. The Epilogue's Xbox 360 files are needed again only if they have to be converted
again, and Setup says so then.

### Steam Deck and Linux

The Steam version has been tried on a Steam Deck. The GOG version and Heroic have not been tried there, reports are welcome.

1. In Desktop Mode, unpack the zip file and copy the Epilogue into `assets` as above.
2. In Steam, choose **Games > Add a Non-Steam Game to My Library** and add `Setup.exe`. In its **Properties > Compatibility**, force the use of Proton. Start it and
   install as above. If the game is not found, choose its folder: Linux folders are under drive `Z:`.
3. Copy the launch option from the bottom of Setup's window (**Copy**) and paste it into the **Properties > Launch options** of Prince of Persia:
   `WINEDLLOVERRIDES="dinput8=n,b" %command%`. Without this the mod does not load.
4. Remove `Setup.exe` from the library again if you like; it is needed only for updates.

**Steam overlay in Desktop Mode (Steam version):** Steam switches it off for this game. Best is to let Steam run it again: exit Steam (**Steam > Exit**), open the
unpacked folder in the file manager, start `fix_steam_overlay.sh` and choose **Execute** if you are asked. If it opens as a text instead, allow it to run in its
**Properties > Permissions**. Start it again to undo the change. If it does not find the game, start it in a terminal with the game's folder behind it. Setup cannot do
this there, because Steam has to be closed. Without the script, `Steam.Overlay=1` in `unsealed.ini` alone lets the mod start the overlay. Both work on a Steam Deck. Other
Linux systems have not been tried, reports are welcome; `unsealed/logs/overlay.log` in the game's folder helps.

**GOG version:** the same steps, wherever you installed it. If you start it with Heroic instead of Steam, add the environment variable `WINEDLLOVERRIDES` with the value
`dinput8=n,b` in the game's settings there. If you start it through Steam, also set `Steam.Overlay=1` in `unsealed.ini`. Setup will download the DirectX 9 file mentioned
above, which only the Steam version brings along.

If Setup does not work there, install the mod on a Windows computer and copy these files from its game folder to the one on the Steam Deck: `dinput8.dll`, `unsealed.ini`,
the folder `unsealed`, `Launcher/d3d9.dll`, `EKShadersPC_dlc.bin` and all `DataPC_*.forge` files with `DLCWorld` or `dlc` in their names. Step 3 is needed then as well.

**Remove:** choose **Uninstall** in Setup. Saved games are kept. Do not load a save of the Epilogue while it is not installed.

## Settings

`unsealed.ini` in the game's folder, open it with a text editor. 1 is on, 0 is off.

| Setting | At first | Effect |
|---|---|---|
| `Launcher.Skip` | 1 | starts the game without the launcher window |
| `Startup.SkipLogo` | 0 | skips the logo at the start |
| `Display.DisplayMode` | borderless | `fullscreen`, `borderless` or `windowed` |
| `Display.ForceExactResolution` | 0 | only for `borderless`: 1 makes the window as large as the resolution instead of stretching it to the whole screen |
| `Display.CenterWindow` | 1 | a window that does not cover the screen opens in the middle, with 0 in the top left corner |
| `Display.PauseInBackground` | 1 | `borderless` and `windowed`: the game stops and is silent while another window is in front, as in `fullscreen`; with 0 it goes on |
| `Display.KeepUIShape` | 1 | menus, HUD and subtitles keep their shape on screens that are not 16:9 (21:9, 16:10); with 0 they are stretched to the whole picture |
| `Display.MaxFPS` | 0 | highest frame rate, 20 to 1000; 0 = no limit |
| `Display.AnisotropicFiltering` | 0 | sharper ground and walls seen at an angle: 2, 4, 8 or 16; 0 = as in the game (4, not on all surfaces) |
| `Display.FOVScale` | 100 | field of view in percent of the game's angle, 50 to 200; cutscenes, fights and fixed cameras keep theirs |
| `Engine.*` | empty | the launcher's settings: resolution, aspect ratio, vertical sync, antialiasing and so on, explained in the file. Empty = as set in the launcher |
| `Menu.FastTransitions` | 0 | skips the transitions of the main menu: 0 plays both, 1 skips closing, 2 skips opening and closing |
| `Cutscenes.HoldToSkip` | 1 | hold jump (Space, or A on a controller) for half a second to skip a cutscene |
| `Cutscenes.SkipKey` | Space | one more key that skips |
| `Controller.ButtonIcons` | empty | icons of the controller's buttons: empty = Xbox, `PlayStation`, or the name of your own icon pack, see below |
| `Steam.Overlay` | 0 | starts the Steam overlay (Shift+Tab), which Steam switches off for this game; for the Steam button of a controller see below. Also set it to 1 for the GOG version added to Steam as a non-Steam game, else the controls stop working when the overlay closes. In `fullscreen` the colours go wrong if Discord's overlay is on as well, `borderless` is fine |
| `Extras.UnlockSkins` | 0 | unlocks all skins, also those that need a code, the finished game or 1001 light seeds |
| `Extras.UnlockArtworks` | 0 | unlocks all artworks in the art gallery |
| `Extras.GhostsFromThePast` | 0 | shows "Ghosts from the Past" under the logo of the title screen: the game has a picture of these words, but never shows it |

An update keeps your settings; Setup only adds new ones that your file does not have yet.

**Your own button icons:** make a folder in `unsealed\buttons` in the game's folder and write its name into `Controller.ButtonIcons`. The icons are PNG files named after
the Xbox buttons: `a`, `b`, `x`, `y`, `lt`, `rt`, `ls`, `rs`, `start` and `back`, for example `a.png`. 128 x 128 pixels are enough; empty borders are cut off, and a
missing file leaves the game's own icon. The game shows these icons only while a controller is connected, next to the key. It has no icons of its own for LB and RB and
shows those of LT and RT.

**Steam button of a controller (Steam version):** Steam switches its overlay off for this game, so the button does not open it. Exit Steam (**Steam > Exit**), start
`Setup.exe` and choose **Fix Steam overlay...**. This changes the game's entry in Steam's local data and sets `Steam.Overlay=1`. Valve does not support it.
This change can be undone by Steam when it updates its data or by you with the same button. You can reapply the fix afterwards.

The game has no option for the resolution. It uses the one that the launcher has saved, on a Steam Deck probably 1280 x 720. To change it, set
`Engine.ScreenResolutionWidth` and `Engine.ScreenResolutionHeight`, or use the launcher (`Launcher.Skip=0`).

## Known limits

* Achievements are left out.
* Skipping cutscenes has been tried in only a few scenes of the main game.
* The Epilogue has been tested in English on Windows 11. It has voices in English, French, German, Italian and Spanish. Reports about other languages, Windows 10 or
  Linux are welcome.
* Another mod's `dinput8.dll`: if it is an ASI loader, Setup installs this mod as `unsealed.asi` beside it (by hand: rename our `dinput8.dll`). Tested with Ultimate ASI
  Loader. With any other `dinput8.dll` the two cannot be used together.
* Small differences from the Xbox 360 version are listed in [notes/differences.md](notes/differences.md).

## Something is wrong

Run **Install or repair** first. Then open an issue and say where in the game it happened, whether you have the Steam or the GOG version, and add the folder
`unsealed\logs` from the game's folder as a zip file. It has the logs of the last ten starts, crash reports and, if Setup failed, its log. Copy it before you uninstall
the mod: **Uninstall** deletes it. Please do not upload game files.

## Building and contributing

Help is welcome: bug reports, fixes, tests in other languages. If you improve something in your own copy, please send it back as a pull request, so that everyone who uses
the mod gets it. For larger changes, open an issue first, so that nobody does the same work twice.

Start with [CONTRIBUTING.md](CONTRIBUTING.md): it explains the parts, how to build them and where the findings about the game are written down. The rules for changes are
in [AGENTS.md](AGENTS.md).

## License

[GPL-3.0](LICENSE), with [permission to combine it with the game](LICENSE-EXCEPTION.md). The release contains parts by others: [THIRD-PARTY.md](THIRD-PARTY.md). Prince of
Persia is a trademark of Ubisoft Entertainment; the game and its files belong to their owners and are not covered by this license.
