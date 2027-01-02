<div align="center">

![Prince of Persia](https://cdn2.steamgriddb.com/logo/b6aef86083b784fdf8a5418bb69d66a1.png)
![Unsealed](.github/assets/unsealed.png)

</div>

<p align="center"><i>Ahriman got out in 2008, but Ubisoft sealed him away again from PC gamers. We broke the seal. Sorry, Elika.</i></p>

---

A mod for Prince of Persia (2008) that brings the Epilogue DLC and quality-of-life improvements to the PC (Steam/GOG/Ubisoft Connect) release.

## Features

### Epilogue

The Epilogue campaign, which picks up the story from the main game's ending and includes new fight mechanics, enemies, power plate, music, voices, etc. It is accessible directly from the main menu under "Bonus content", just like on consoles. Available in all languages the game supports: English, French, Spanish, German, Italian, and Dutch (with English voices, like the main game).

**The game and the Epilogue data are not included.** You need the PC game (Steam, GOG, or Ubisoft Connect) and your own copy of the Epilogue for Xbox 360 or PS3.

### Improvements

- Launcher and intro logo skip
- Custom FPS limit (or uncapped)
- Borderless and windowed modes
- Ultrawide support without stretching the UI
- Custom field of view (FOV) setting
- PlayStation button prompts
- Steam overlay compatibility fix
- and more!

## Install

1. Download and unzip the file from the [latest release](https://github.com/laymonage/pop-unsealed/releases/latest).
2. Copy the Epilogue for Xbox 360 or PS3 into the `assets` folder next to `Setup.exe`. This may be a single package (~650 MB file for Xbox 360, ~540 MB `.pkg` file for PS3) or the files from it. Optional: you can install the improvements only, without the Epilogue.

   Compatible packages:

   <details>
   <summary>Xbox 360</summary>

   | Field | Value |
   | --- | --- |
   | Title ID | `5553080C` |
   | Content ID | `CFDE1CB059F4655442FB4E8A7317144EFCAF7F9F55` |
   | SHA-1 | `A56D0A58FA47D03452003BEBB96DEC585EF71DB9` |

   </details>

   <details>
   <summary>PS3 (Europe)</summary>

   | Field | Value |
   | --- | --- |
   | Title ID | `BLES00389` |
   | Content ID | `EP0001-BLES00389_00-POP0DLCEPILOGUE1` |
   | SHA-1 | `77A4529BE0B15B11BD43344C35DA7B28352FC4F2` |

   </details>

   <details>
   <summary>PS3 (USA)</summary>

   | Field | Value |
   | --- | --- |
   | Title ID | `BLUS30214` |
   | Content ID | `UP0001-BLUS30214_00-POP0DLCEPILOGUE1` |
   | SHA-1 | `EE3A1E1C9C6C9001DE1347E8725417C82AF42FA5` |

   </details>

3. Start `Setup.exe`, check the game's folder, choose whether to install the Epilogue or the improvements only, and choose **Install or repair**. Installing the Epilogue takes a few minutes (depending on your computer) and needs ~4 GB of free space while it works, 1.2 GB afterwards.
4. If you would like to use the Steam overlay, exit Steam and click on the "Fix Steam overlay..." button. Setting `Steam.Overlay=1` in `unsealed.ini` alone uses a workaround by starting the overlay from the mod, but it only works with the keyboard and does not work with the Home/Guide button on a controller. The fix changes Steam's local data so it runs the overlay as normal instead.
5. Go to the game's installation folder and edit `unsealed.ini` to your liking (e.g. `MaxFPS`, `ScreenResolutionWidth`, `ScreenResolutionHeight`).
6. Start the game as usual. To start the Epilogue, go to **Bonus content** > **Epilogue**.

If there is a new update, you can run the new Setup the same way. The Epilogue's Xbox 360 or PS3 files are needed again only if they have to be converted again. Setup will tell you if this is the case.

Windows may warn about `Setup.exe` because it is not signed. If the game is in a folder that needs administrator rights, run `Setup.exe` as administrator.

The Epilogue's shaders need a DirectX 9 file (`d3dx9_39.dll`). If it doesn't exist in the game's folder or in Windows, Setup downloads it from Microsoft (1.4 MB). It does not use the internet for anything else.

If you only want the improvements without the Epilogue, you can also copy everything in the folder `files` into the game's folder. The Epilogue can still be installed later with the above steps.

### Steam Deck and Linux

1. In Desktop Mode, unpack the zip file and copy the Epilogue into `assets` as above.
2. If you have not played the game on this computer yet, start it from Steam once and close it again. Then run `setup.sh` (choose Launch when asked) and install as above.
3. Copy the launch option from the bottom of Setup's window. Then, right click on Prince of Persia in your library and select **Properties**. In the **General** tab, paste the value into the **Launch options** box:
   ```
   WINEDLLOVERRIDES="dinput8=n,b" %command%
   ```
4. If you would like to use the Steam overlay when launching the game from Desktop Mode, exit Steam and run `fix_steam_overlay.sh` (choose Launch when asked). This is optional. Setting `Steam.Overlay=1` in `unsealed.ini` already lets the mod start the overlay, but the script lets Steam launch the overlay itself.

The Steam version has been tried on a Steam Deck. The GOG version and Heroic have not been tried there, reports are welcome.

If `setup.sh` does not work, open Steam, choose **Games > Add a Non-Steam Game to My Library**, add `Setup.exe` and start it from there. This is also the way for the GOG version. You can remove it from the library afterwards.

If Setup does not work on Linux at all, install the mod on a Windows computer and copy these files from its game folder to the one on Linux:

- `dinput8.dll`
- `unsealed.ini`
- the folder `unsealed`
- `Launcher/d3d9.dll`
- `EKShadersPC_dlc.bin`
- all `DataPC_*.forge` files with `DLCWorld` or `dlc` in their name

Don't forget setting the `WINEDLLOVERRIDES` option from step 3.

## Uninstall

Choose **Uninstall** in Setup. Saved games are kept. Do not load a save of the Epilogue while it is not installed.

## Settings

`unsealed.ini` in the game's folder, open it with a text editor. `1` is on, `0` is off, unless noted.

If Unsealed is updated, your settings will be kept. Setup only adds new ones that your file does not have yet.

### Startup, menu, and cutscenes

| Setting | Default | Effect |
|---|---|---|
| `Launcher.Skip` | `1` | Starts the game without the launcher window. |
| `Startup.SkipLogo` | `0` | Skips the Ubisoft logo at the start. |
| `Menu.FastTransitions` | `0` | Skips the transitions of the main menu: 0 plays both, 1 skips closing, 2 skips opening and closing. |
| `Cutscenes.HoldToSkip` | `1` | Hold the jump button (<kbd>Space</kbd>, or <kbd>A</kbd> on a controller) for half a second to skip a cutscene. |
| `Cutscenes.SkipKey` | `Space` | An additional key for skipping cutscenes (keyboard only). |

### Display

| Setting | Default | Effect |
|---|---|---|
| `Display.DisplayMode` | `borderless` | `fullscreen`, `borderless` or `windowed` |
| `Display.ForceExactResolution` | `0` | Only for `borderless`: 1 makes the window as large as the resolution instead of stretching it to the whole screen. |
| `Display.CenterWindow` | `1` | A window that does not cover the screen opens in the middle, with 0 in the top left corner. |
| `Display.PauseInBackground` | `1` | `borderless` and `windowed`: the game stops and is silent when the window is inactive; with 0 it goes on. |
| `Display.KeepUIShape` | `1` | Menus, HUD and subtitles keep their shape on screens that are not 16:9 (21:9, 16:10); with 0 they are stretched to the whole picture. |
| `Display.MaxFPS` | `0` | Highest frame rate, `20` to `1000`. Setting it to `0` removes the limiter. |
| `Display.FixHighFPS` | `1` | Above 30 fps, some cameras, hair, and loose cloth move too fast in the original game, and the Prince slides down slopes too slowly. With `1` they move as at 30 fps; `0` = as the game does. |
| `Display.AnisotropicFiltering` | `0` | Sharper ground and walls seen at an angle: `2`, `4`, `8` or `16`; `0` = default (`4`, not on all surfaces). |
| `Display.FOVScale` | `100` | Field of view (in percent) of the game's angle, `50` to `200`. Cutscenes, fights, and fixed cameras keep theirs. |
| `Display.DrawDistance` | `100` | Draw distance (in percent) of the game's distances, `100` to `1000`. With `400`, for example, grass and smaller objects no longer appear while you come closer. Note: the game hasn't been fully tested with high draw distances, expect visual glitches. |
| `Display.ShadowResolution` | `1024` | Sharper shadows, most visible in the distance: `2048` or `4096`; `1024` = default. |
| `Engine.*` | empty | The launcher's settings: resolution, aspect ratio, vertical sync, antialiasing and so on, explained in the file. Empty = as set in the launcher. |

### Visual effects

| Setting | Default | Effect |
|---|---|---|
| `Effects.DepthOfField` | `1` | The blurred background, for example in fights; `0` switches it off, like the next five. |
| `Effects.Bloom` | `1` | The glow around bright things. |
| `Effects.RadialBlur` | `1` | The smeared edges of the picture in fights. |
| `Effects.EdgeLines` | `1` | Bright lines on the edges of the scenery. |
| `Effects.Vignette` | `1` | The darker border of the picture. |
| `Effects.Outlines` | `1` | The black outlines of the characters. Dark lines that are part of their textures stay. |
| `Effects.AssassinFilter` | `0` | `1` switches on an unused filter that is still in the engine: less colour, more contrast, much darker. |

### Controller and Steam overlay

| Setting | Default | Effect |
|---|---|---|
| `Controller.ButtonIcons` | empty | Icons of the controller's buttons. If empty, the game's built-in Xbox textures are used. Otherwise, use the name of your own icon pack in `buttons/`. The mod ships with `PlayStation` and `Xbox` textures that you can use or swap. See below section on custom button prompts. |
| `Controller.ButtonPrompts` | `auto` | The icons in the prompts of fights, hints, the combo list, and menus.<br>`auto` = automatically switch based on the last input device: controller icons for controller, action icons for mouse and keyboard.<br>`controller` = always shows the controller's buttons instead of the icons for the actions (jump, sword, gauntlet, Elika, and so on), as on the consoles. They are also shown when you play with the keyboard; hints then name the key as well, which they leave out while a controller is connected.<br>`original` = as the game does: always the icons for the actions. Hints name the key, and the button as well while a controller is connected.<br>`auto` and `controller` use the icons of `Controller.ButtonIcons`, or the `Xbox` ones if that is empty. |
| `Controller.ControllerView` | `0` | Shows a picture of the controller with its buttons in Options > Controls > Xbox 360 Controller, as on the consoles, instead of a list. Uses the picture of `Controller.ButtonIcons`, or the game's own Xbox one if that is empty. With the PlayStation picture the menu item says "PlayStation" instead of "Xbox 360". The labels are for the default buttons. |
| `Steam.Overlay` | `0` | Starts the Steam overlay (<kbd>Shift + Tab</kbd>), which Steam switches off for this game. If you use the Home/Guide button on a controller, apply the fix from Setup (see install step 4). Also set it to `1` if you add the GOG version to Steam as a non-Steam game, otherwise the controls stop working when the overlay is closed. In `fullscreen`, the colours may go wrong if Discord's overlay is on as well. |

### Extras

| Setting | Default | Effect |
|---|---|---|
| `Extras.UnlockSkins` | `0` | Unlocks all skins, also those that need a code, the finished game, or 1001 light seeds. Does not modify your save game. |
| `Extras.UnlockArtworks` | `0` | Unlocks all artworks in the art gallery. Does not modify your save game. |
| `Extras.GhostsFromThePast` | `0` | Shows the unused "Ghosts from the Past" texture under the logo in the title screen. |

### Cheats

These are experimental and only briefly tested.

| Setting | Default | Effect |
|---|---|---|
| `Trainer.OneHitKill` | `0` | Kills enemies in one hit, in the main game and in the Epilogue. In a tutorial the enemy can only be killed after the hints. In the Epilogue, a hit turns the Warrior into the Hunter, who dies in one hit, and in the last fight a hit takes you and the King to the ledge or the throne, where you win by tapping the button. |
| `Trainer.NoDamage` | `0` | Enemies can knock the Prince around but not wound him, so Elika never has to save him in a fight. Falls are not affected. |
| `Trainer.ElikaNeverDown` | `0` | Enemies can still catch Elika and throw her, but she gets up at once instead of staying on the ground. |
| `Trainer.NoclipKey` | empty | The key that switches flying through walls on and off, for example `F5`. Empty = off.<br>**Fly where you look:** move as usual<br>**Up:** jump (<kbd>Space</kbd> or <kbd>A</kbd>)<br>**Down:** guard (right mouse button or <kbd>RT</kbd>)<br>**Faster:** <kbd>Shift</kbd>, or talk (<kbd>T</kbd> or <kbd>LT</kbd>)<br>It waits during fights, cutscenes, and rescues. Be careful with your saves, as flying past parts of the story might cause issues with game progression. |
| `Trainer.FreeCamKey` | empty | The key that switches a free camera on and off, for example `F6`. Empty = off.<br>It flies with the same controls as noclip. The Prince stays where he is, but enemies can still attack him. |

### Troubleshooting

| Setting | Default | Effect |
|---|---|---|
| `Troubleshooting.Log` | `1` | Writes what the mod does into `unsealed\logs\unsealed.log`, which helps with bug reports. With `0`, only the version and crashes are written. |

## Custom button prompts

Make a folder in `unsealed\buttons` in the game's folder and write its name into `Controller.ButtonIcons`. Place the icons in the new folder as PNG files named after the Xbox buttons: `a`, `b`, `x`, `y`, `lt`, `rt`, `ls`, `rs`, `start` and `back`, for example `a.png`.

Icons of 128x128 pixels are enough. Empty borders are cut off, and a
missing file uses the game's own icon as fallback. With `Controller.ButtonPrompts=auto` they take the place of the icons for the actions while the controller is the last input device, and with `controller` always, with or without a controller. With `original` the game shows them only while a controller is connected, next to the key.

If you have remapped your controller's buttons, for example with Steam Input, copy icons from the `Xbox` or `PlayStation` folder into your own folder and rename them. The file name is the button that the game expects, and the picture is the button that you press. For example, if you have swapped A and B, copy `Xbox\b.png` as `a.png` and `Xbox\a.png` as `b.png`.

For `Controller.ControllerView=1`, the folder can also have a picture of the whole controller. Copy `Xbox\controller.png` or `PlayStation\controller_ps.png` and change it. The file name decides where the game places the labels: as for the Xbox controller or as for the PlayStation controller. If the folder has both, `controller.png` is used. The size is 512x256 pixels, or 2 or 4 times that.

The game's prompts use the same icon for LB as for LT, and the same for RB as for RT, so `lt.png` and `rt.png` change both. The `Xbox` and `PlayStation` folders also have `lb.png` and `rb.png` (L1 and R1). They are used with `Controller.ButtonPrompts=auto` and `controller`; with `original` they are only there for you to copy under another name. For example, if you press LB to jump, copy `Xbox\lb.png` as `a.png`.

## Compatibility with other mods

* Mods with an ASI loader: if another mod's `dinput8.dll` is an ASI loader, Setup installs this mod as `unsealed.asi` beside it (by hand: rename Unsealed's `dinput8.dll` to `unsealed.asi`). Tested with Ultimate ASI Loader.
* Other `dinput8.dll` mods: incompatible without an ASI loader.
* [DXVK](https://github.com/doitsujin/dxvk) (Vulkan instead of Direct3D 9): works on Windows, but is not needed, because the game looks the same. To try it, copy `d3d9.dll` from the `x32` folder of its release next to the game's exe, not into the `Launcher` folder. Delete it to go back. Briefly tested with the Steam version.

## Known limits

* Achievements are left out.
* Not all cutscenes in the main game have been allowed to skip.
* The Epilogue has been fully tested in English on Windows 11. It has voices in English, French, German, Italian and Spanish. Other languages were briefly tested. Reports about other languages, Windows 10, or
  Linux are welcome.

## Bug reports

Ensure you have the latest version, then open the Setup application and choose **Install or repair** first.

If the bug is still there and you have set `Troubleshooting.Log` to `0`, set it back to `1` and let the bug happen again. Then open an issue and say where in the game it happened, whether you have the Steam, the GOG, or the Ubisoft Connect version, and add the folder
`unsealed\logs` from the game's folder as a zip file. It has the logs of the last ten starts, crash reports and, if Setup failed, its log. Copy it before you uninstall
the mod: **Uninstall** deletes it. Please do not upload game files.

## Building and contributing

Help is welcome: bug reports, fixes, tests in other languages. If you improve something in your own copy, please send it back as a pull request, so that everyone who uses
the mod gets it.

Start with [CONTRIBUTING.md](CONTRIBUTING.md): it explains the parts, how to build them and where the findings about the game are written down. The rules for changes are
in [AGENTS.md](AGENTS.md).

## AI disclosure

This project was made with the assistance of AI, otherwise it would take months (if not years) to be possible.

## License

[GPL-3.0](LICENSE), with [permission to combine it with the game](LICENSE-EXCEPTION.md). The release contains parts by others: [THIRD-PARTY.md](THIRD-PARTY.md).
Prince of Persia: Unsealed is an unofficial, fan-made project. Prince of Persia is a trademark of Ubisoft Entertainment.
This project is not affiliated with or endorsed by Ubisoft. The game and its files belong to their owners and are not covered by this license.
