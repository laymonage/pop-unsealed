# pop-unsealed

Play the **Epilogue** of Prince of Persia (2008) on PC. The DLC came out only for Xbox 360 and PlayStation 3; this mod converts the files of the Xbox 360 version and
adds the code that the PC game lacks. It also has a few improvements for the main game, which work without the Epilogue too.

> **Before 1.0:** expect a bug here and there, and keep a copy of your saved games.

**No game files are included.** You need the PC game (Steam or GOG) and your own copy of the Epilogue for Xbox 360. This is a fan project, not connected with or
endorsed by Ubisoft.

## What you get

* The whole Epilogue: story, fights, enemies, traps, the new power plate, music and voices, in the main menu under **Bonus content**, as on the Xbox 360.
* Your main game and its saves stay as they are; you can switch between the two games in the menu.
* Extras for both games:
  * skip cutscenes by holding the jump button
  * start without the launcher window, and without the logo
  * fullscreen, borderless or windowed

## Install

1. Download the zip file from the releases page and **unpack all of it**.
2. Copy your Xbox 360 files into the `assets` folder next to `Setup.exe`:
   * the Epilogue: the package (one file of about 650 MB, with a long name and no extension) or the files from it. Folders around it do not matter.
   * optional: an image (`.iso`) of the Xbox 360 game's disc. Two whispers in the Ballroom are only on the disc; without it they are silent.
3. Start `Setup.exe`, check the game's folder and choose **Install or repair**. It takes a few minutes and needs 4 GB of free space while it works (5 GB with the
   disc image), 1.2 GB afterwards.
4. Start the game as usual: **Bonus content**, then **Epilogue**.

Windows may warn about `Setup.exe` because it is not signed. If the game is in a folder that needs administrator rights, start Setup as administrator.

**Only the improvements, without the Epilogue:** start Setup with an empty `assets` folder and it offers this. By hand: copy `dinput8.dll` and `unsealed.ini` from `files`
into the game's folder, and `d3d9.dll` into its `Launcher` folder (this one skips the launcher).

**Update or repair:** run the new Setup the same way. The Epilogue is needed again only if its files have to be converted again.

**Remove:** choose **Uninstall** in Setup. Saved games are kept. Do not load a save of the Epilogue while it is not installed.

## Settings

`unsealed.ini` in the game's folder, open it with a text editor. 1 is on, 0 is off.

| Setting | At first | Effect |
|---|---|---|
| `Launcher.Skip` | 1 | starts the game without the launcher window |
| `Startup.SkipLogo` | 0 | skips the logo at the start |
| `Display.DisplayMode` | borderless | `fullscreen`, `borderless` or `windowed` |
| `Menu.EpilogueSaves` | 1 | opens the Epilogue's saved games at once |
| `Cutscenes.HoldToSkip` | 1 | hold jump (Space, or A on a controller) for half a second to skip a cutscene |
| `Cutscenes.SkipKey` | Space | one more key that skips |
| `Steam.Overlay` | 0 | starts the Steam overlay, which Steam switches off for this game. New: please report if the controls misbehave with it |
| `Extras.UnlockOutfits` | 0 | unlocks the two outfits that the Xbox 360 game unlocks with the Epilogue |

An update keeps your `unsealed.ini`, so settings that are new in it are missing there. Add them by hand, for example `[Steam]` and below it `Overlay=1`.

The resolution is set in the launcher (`Launcher.Skip=0`) or in the game's options.

## Known limits

* Achievements are left out.
* Skipping cutscenes has been tried in only a few scenes of the main game.
* The Epilogue has been tested in English on Windows 11. It has voices in English, French, German, Italian and Spanish. Reports about other languages, Windows 10 or
  Linux are welcome.
* Another mod's `dinput8.dll`: if it is an ASI loader, Setup installs this mod as `unsealed.asi` beside it (by hand: rename our `dinput8.dll`). Tested with Ultimate ASI
  Loader. With any other `dinput8.dll` the two cannot be used together.
* Small differences from the Xbox 360 version are listed in [notes/differences.md](notes/differences.md).

## Something is wrong

Run **Install or repair** first. Then open an issue and say where in the game it happened, whether you have the Steam or the GOG version, and add `unsealed.log` from the game's folder
(start the game again only after copying it) and, after a crash, the newest files from `unsealed_logs`. If Setup itself failed, add `unsealed_setup.log`. Please do not upload game files.

## Building and contributing

Help is welcome: bug reports, fixes, tests in other languages. If you improve something in your own copy, please send it back as a pull request, so that everyone who uses
the mod gets it. For larger changes, open an issue first, so that nobody does the same work twice.

Start with [AGENTS.md](AGENTS.md): it explains the parts, how to build them and where the findings about the game are written down. How a release is made:
[notes/installer.md](notes/installer.md).

## License

[GPL-3.0](LICENSE), with [permission to combine it with the game](LICENSE-EXCEPTION.md). The release contains parts by others: [THIRD-PARTY.md](THIRD-PARTY.md). Prince of Persia is a trademark of Ubisoft Entertainment; the game and
its files belong to their owners and are not covered by this license.
