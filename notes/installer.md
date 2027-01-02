# Installer and release

| Part | Role |
|---|---|
| `src/setup/setup.cpp` -> `Setup.exe` | the window; starts `tools/setup.py` and shows its lines |
| `tools/setup.py` | find the game, unpack, convert, install, repair, uninstall; usable from a checkout |
| `tools/steam_overlay.py` | allows Steam's overlay for the game (`disableoverlay` in Steam's local data), used by `setup.py overlay` |
| `tools/setup_linux.py`, `src/setup/setup.sh` | Linux and Steam Deck: opens `Setup.exe` with the Proton and the prefix of the game |
| `tools/stfs.py` | reads the Xbox 360 package of the DLC |
| `tools/ps3pkg.py` | reads the PS3 package of the DLC |
| `tools/sfx_gaps.py` | sounds that the Epilogue lacks and only a console's main game has: packs or downloads `sfx-gaps.zip` |
| `tools/buttons.py` | the PlayStation and Xbox button icons: packs or downloads `buttons.zip` |
| `tools/preflight.py` | checks before a release that checksums, `sfx-gaps.zip`, and ffmpeg are there and up to date |
| `tools/ffmpeg/build.sh` | small ffmpeg.exe (2.7 MB): XMA, ATRAC3, PCM, and Vorbis only, plain C |
| `tools/build_release.py` | packs everything with a cut-down Python: `out/release/pop-unsealed-V.zip`, 11 MB |

Build a release: `tools\build_pc.bat`, `tools/ffmpeg/build.sh WORK out/build/ffmpeg` (Linux or WSL, about a minute), `tools\native\build.bat`, `python tools/shaders.py host`, `python tools/sfx_gaps.py fetch`, `python tools/preflight.py`,
`python tools/build_release.py --version V`. The release must have `ffmpeg-source.tar` beside the zip (LGPL). New parts by others go into `THIRD-PARTY.md`. No game files are needed. `.github/workflows/build.yml` does the same on GitHub; a tag `v...` makes a **draft** release, marked as a pre-release if the tag has a hyphen (`v1.0.0-rc2`).

**buttons.zip** (icons of the PS3 and the Xbox 360 version) works like `sfx-gaps.zip` below: attached to `build-files`, address and SHA-256 in `tools/buttons.py`, `python tools/buttons.py fetch` before building. Setup puts the icons
into `unsealed\buttons\PlayStation` and `Xbox` and lists them; a changed icon and other packs belong to the player: they are neither overwritten nor removed. They do not count for `converter_id`.

**sfx-gaps.zip** (two whispers in five languages, and three clash sounds for the PS3's files) is game content, so it is not in git: it is attached to the pre-release `build-files` on GitHub (keep that release and its tag), and `tools/sfx_gaps.py` has its address (`URL`) and SHA-256. `sfx_gaps.py pack --ps3-dir DIR` makes the same file, byte for
byte, from the files of the 360's and the PS3's main game. Up to v1.0.0 it was `whispers.zip`, without the clash sounds; that file has to stay attached, builds of older versions fetch it.
Without the file Setup works too: the sounds are silent, and as the file is part of `converter_id`, the result is not compared with `expected.json`. **Preflight** stops the build of a tag; on other pushes it only warns.

## How it behaves

* One folder for the player's files, `assets` next to `Setup.exe` unless another one is chosen. It is searched with its subfolders for a package (Xbox 360 or PS3) or its files. The Epilogue's files are checked by SHA-256 (`dlc_files` and `ps3_dlc_files` in `data/tables.json`).
  With both consoles' files there Setup takes the Xbox 360's, with which the port was made and tried. The PS3 packages for Europe and the USA have the same files. The main game's package from the PS3 store has
  another build of the Epilogue: it does not convert without errors (tried) and is not accepted.
* The player chooses between "Epilogue and improvements" and "Improvements only" (`--improvements`: the two DLLs and `unsealed.ini`). Setup presets what is installed, and the Epilogue
  for a new installation; it never installs less than what was chosen, it says what is missing. Going back to only the improvements removes the Epilogue's files, after a question (`--remove-epilogue`).
* By hand: the release's folder `files` is laid out like the game folder and has nothing else in it; copying its content there does the same as "Improvements only". The loader then leaves out everything that belongs to the Epilogue.
* Everything temporary is in `<game>\unsealed\tmp` and goes away, also after a failure. 4 GB are asked for. After a stop by force the next run removes it.
* The game folder changes only at the end, by renaming, the loader last. `unsealed\files.json` lists what was installed. Files of other mods are never replaced or removed.
* Installing again renews only the DLLs, unless converted files are damaged or would come out differently: then the package is needed again. They are up to date if they are from the same
  converter (scripts, `data/`, ffmpeg) or have the hashes in this release's `data/expected.json`. So a change of the converter that gives the same files costs the player nothing, if `expected.json` was renewed.
* The version (`tools/version.txt`; in the DLL from `UNSEALED_VERSION` when it is built) is in Setup's title, in `unsealed\files.json` and in the first line of `unsealed.log`.
* Everything of ours that the game or the player does not need elsewhere is in `<game>\unsealed`: `files.json`, `buttons`, `logs`, `tmp`. The forges and the shader pack stay beside the game's own, `unsealed.ini` beside the exe.
* `unsealed\logs\setup.log` stays only after a failure and has the error itself. Uninstall also removes `unsealed\logs`, and what an installation ended by force left behind.
* Shaders are built with Microsoft's `d3dx9_39.dll`, checked by SHA-256 (`find_compiler`): from `Aug2008_d3dx9_39_x86.cab` in the game's `DirectX` folder (Steam version only) or in the folder with the
  Xbox 360 files, else the one of Windows, else that cabinet is downloaded from Microsoft (1.4 MB). This is the only time Setup uses the internet.
* `unsealed.ini` is replaced or removed only if the player never changed it. Otherwise Setup adds the settings it lacks, with their comments and the template's value, and
  says which ones; the rest stays byte for byte. A line that the player deleted comes back that way.

## Read-only files, brackets in the folder's name (2027-01-01)

* The retail version's files can be read-only. Setup took such an exe for a running game and refused, also as administrator. It now leaves read-only exes out of that check and looks at the mod's own DLL too.
  If the exes are read-only and the mod is not installed yet, a running game is not noticed.
* `glob` takes `[2008]` in a folder's name for a wildcard, and the converter found no files of the game. Setup starts it in the game's folder with relative paths, so the converter and its id stay the same.
* Checked with `tools/setup.py` on a copy of the GOG game in `Prince of Persia [2008]`, all files and the folder read-only: Epilogue installed with the hashes of `expected.json`, installed again, uninstalled,
  the game's files untouched. **Not checked:** the packed release, Linux, the result in the game.
* A game without the voice files of some languages (`DataPC_StreamedSoundsFre.forge`, ...) could not get the Epilogue: "data ... is neither in the DLC nor in the PC game", 72 problems with only the English file.
  DLC sounds play 93 stream files of the main game (18 in each language, 3 common ones), and the converter read their size, sample rate, channels, and samples from them. These numbers are now in `data/tables.json`
  (`pc_streams`), so the converter does not open these files and the result is the same without them. Checked with only the common and the English file: Setup with the Xbox 360's and the PS3's files on copies of the GOG
  game gives the hashes of `expected.json`; opening and the King's first fight in English (GOG). **Not checked:** whether the reused voices are heard, and Steam in the game.
* Such copies show in the logs: `unsealed.log` names those of the game's 18 forges that are missing ("game files: ...") at each start, and the voice file of the game's language if it is not there ("streams: ... not present").
  `setup.log` names them too, and Setup's window says it in one line without the names. Steam, GOG, and Ubisoft Connect have the same 18. Only their existence is checked. Seen on GOG: with English only, complete (nothing is logged), and
  without the file of the game's own language, where the Epilogue starts as well. **Not checked:** the retail version's files, the note in Setup's window, and Steam.

## Linux and Steam Deck (2026-12-27)

* Checked in Debian's Wine (a container, Steam's folders imitated), packed release, Steam version's files: Setup finds the game through drive Z: (`games.py`), its window opens, and installing the Epilogue gives
  the same files as on Windows (no note about other hashes). All the programs (Python, ffmpeg, fxhost) run.
* Wine's own `d3dx9_39.dll` fails at 106 of the Epilogue's shaders (syntax errors). So the DLL from the game's `DirectX` folder is used, under another name, else Wine would take its own.
  The GOG version has no such folder: the file is downloaded there (see above). The shaders built with it from the GOG version's files are the same as on Windows.
* One of four full installations in the container (one with the Steam version, three with GOG; the others gave the right files) ended with a page fault in the converter, as it began to convert the sounds. Cause not known; 2,200 ffmpeg runs in a row did not repeat it.
  Setup now starts the converter again after such a crash (Wine only, twice at most; finished sounds are kept). Tried with imitated crashes only.
* A GOG game installed with Heroic is found through Heroic's `gog_store/installed.json`. Its format is from memory, tried with an imitated file only.
* The mod needs `WINEDLLOVERRIDES="dinput8=n,b" %command%` in the launch options; Setup's window shows them at the bottom with a Copy button (only under Wine). The Steam overlay fix is refused: Setup cannot see there whether Steam runs.
* **On a Steam Deck** (tried by the user, 2026-12-27, Steam version, Proton, Desktop Mode): Setup finds the game, Copy pastes into Steam, the converter ran without a crash, the game starts without the launcher, the
  Epilogue's graphics, sound and controller work. In its logs shaders missing from the pack are compiled in the game (33 to 95 ms each); the only `MISSING` ones are 1a to 27, right after the start,
  and the same 14 are missing on Windows (Steam and GOG). **Not checked:** GOG and Heroic there.
* **Steam overlay there:** disabled for the game as on Windows. `[Steam] Overlay=1` alone lets the mod start it (`config.md`), but the clean way is that Steam does. Setup is started from Steam, so it ends when Steam does,
  but the change of Steam's data needs Steam closed. So `fix_steam_overlay.sh` (`src/setup/fix_steam_overlay.sh`, `tools/steam_overlay_linux.py`) does it with the system's Python and the same code as Setup, with dialogs of
  kdialog or zenity. Checked in Ubuntu without a desktop (questions in the terminal), on imitated folders and a copy of Steam's file from Windows: allow, undo, cancel, Steam running, no mod, no Steam.
  Steam is looked for in `~/.local/share/Steam`, where the link `~/.steam/steam` leads, and in Flatpak's and Snap's folders (`games.py`; Snap's is from memory). With several the one that the game belongs to is changed, for a library that two of them use the
  one that ran last. Elsewhere the script takes the game's folder as its argument. Also checked with imitated folders only: an old native Steam beside Flatpak, Snap, a link to another folder, a second drive, a shared library.
  On the Steam Deck (2026-12-27) the user ran it with the real file of Steam, and the overlay works in the game. Not reported: whether it was started with a double click and which dialogs came. **Not checked:** other distributions.

## setup.sh (2026-12-28)

* Opens `Setup.exe` without adding it to Steam: with the Proton that Steam last used for the game (a path in `steamapps/compatdata/19980/config_info`), in the game's own prefix, inside the
  "Steam Linux Runtime" that this Proton asks for (`toolmanifest.vdf`) if Steam has downloaded it. The game must have been started once from Steam. Setup gets the game's folder through `UNSEALED_STEAM_DIR`.
* Setup itself still needs Wine, in whatever language it is written: the shaders are built with Microsoft's 32-bit `d3dx9_39.dll`, and Wine's own compiler fails at 106 of them.
* It switches off Xalia (`PROTON_USE_XALIA=0`), Proton's help for controllers: that puts a frame around the launch option box, in a window of its own that stays on top of other programs. Seen on a Steam Deck with
  Proton 11.0-3, gone with the setting (the user, 2026-12-28). Setup added to Steam as a game of its own still has it.
* Steam version only. GOG and Heroic: add `Setup.exe` to the launcher as before.
* Checked in a container (Ubuntu 24.04, GE-Proton 11-20, Steam Linux Runtime 4, Steam's folders imitated, the prefix made by Proton): the window opens with the game found, the Epilogue installs with all hashes as
  expected, closing it is no error; the game in `/run/media/...` and in `/data`: found. With imitated folders: no game, never started, Proton gone, runtime missing.
  On a Steam Deck the user installed the Epilogue with it (2026-12-28); started by double click, and the Epilogue runs with sound.
  **Not checked:** Steam from Flatpak or Snap.

## Progress and time (2026-12-28)

From a checkout `setup.py` says at the end how long each step took; a release does not. A full installation on the developer's computer (16 threads, 2026-12-28): read 12 s, compare 6 s, sounds 47 s, write 15 s, shaders 12 s; starting ffmpeg 17 ms. The bar's parts (`PHASES` in `setup.py`) follow these
times. The window counts the seconds while a step reports nothing.

* Comparing sounds took about 46 s with 8 threads, because the game's forges were unpacked two more times on one thread. Now `objindex.py` keeps the sound objects while it reads them (1.1 GB in `tmp`, removed before the
  Epilogue's files are written; at most 3.3 GB were in use in all).
* **Under Proton** (the container above, 8 threads) starting ffmpeg takes 0.11 s, on Windows 0.02 s. With two starts for each sound, about 6,500, an installation took 338 s there; now 223 s (read 30 s, compare 18 s,
  sounds 104 s, write 33 s, shaders 23 s).
* **On a Steam Deck** (the user, 2026-12-28, Steam version, through `setup.sh`): 346 s (read 58 s, compare 17 s, sounds 171 s, write 41 s, shaders 59 s; starting ffmpeg 120 ms). Before all these changes it was 10 minutes or more, by the user's estimate.
* `Codec.prepare` in `audio.py` gives each start of ffmpeg up to 50 sounds, 131 starts in all. The 6,470 files are the same as one by one. Groups of 25, 50 and 100 took 38.5, 39.8 and 39.4 s on Windows (8 threads), one by one
  47.8 s. If a group fails its sounds are converted one by one, so the error is that of the sound; tried with four kinds of damaged sounds.
* An ffmpeg for Linux would save only the few seconds that the starts still take, and might give other bytes.

## "Fix Steam overlay..." (2026-12-27)

* Only for the Steam version (`appmanifest_19980.acf` beside `common`) with the mod installed, never part of Install. Why it is needed: `config.md`, Overlay.
* Steam has to be closed. Every size and checksum of Steam's file is checked first; a format other than 0x0756442A is refused and nothing is changed. Steam before November 2026 had a single `appinfo.vdf`: refused as well.
* Sets `Overlay=1`, because without it the controls stop when the overlay closes. Undoing it leaves that setting as it is.
* `unsealed\files.json` keeps Steam's change number of the entry (`steam_overlay`). Uninstall offers to undo the change only if the number is still the same: with another one the value is Valve's own.
* Checked with the packed release on copies of Steam's file and a stand-in for the game folder, also through the window: allow, undo (file identical to the original), repair, uninstall with undo, nine damaged
  or unknown files, Steam running. **Not checked:** the button on a real Steam folder; the user tried the same change made by an earlier script.

## Beside other mods (2026-12-25)

* Our `dinput8.dll` renamed to `unsealed.asi` works under Ultimate ASI Loader 10.1.4. Setup does that by itself when the game folder's `dinput8.dll` is not ours and has ".asi" in it;
  any other foreign `dinput8.dll` is refused. A DLL counts as ours by its content, not by our list of files: another mod may have replaced it since.
* The ASI loader under another name (`d3d9.dll`) puts the exe's import slots back when it starts. Our hook of GetCommandLineA was gone and the mod silently off; the Epilogue
  then crashed. Now the function itself is hooked as well (`main.cpp`).
* Present twice (`dinput8.dll` and `.asi`): only the first one works, by a mutex.
* Test: `PCTEST_ASI=<dinput8.dll of the ASI loader>` with `pctest.py` or a scenario. Checked with the Epilogue's opening on GOG and Steam: alone, as `.asi`, and twice with the
  loader as `d3d9.dll`; on GOG also the loader as `d3d9.dll` with only our `dinput8.dll`. Not checked: other ASI loaders, other mods of the game, an ASI loader's `scripts` or `plugins` folder.

## Facts about the converter's result (2026-12-25)

* Same files from the Steam and the GOG game, and in repeated runs from nothing. Two threads could once collide in the sound cache and lose a sound: fixed, and any
  problem ends the conversion now.
* The object index has the forges in the order in which its processes finish, and for seven sounds in memory that the PS3's conversion takes from the PC game the forges have copies that differ in one
  byte (19 in DE, 18 in HC, 15 in LR, ...: probably the area, a guess). So the PS3's result was not always the same. `objindex.load` sorts by forge since 2027-01-01: two installations, from the European and the American
  package, are equal, and the 360's result stayed the same. The 360's own files have 15 or 20 there; what the byte does is not known.
* `data/expected.json` has the SHA-256 of the result and the id of the converter that made it (`converter_id` in `setup.py`: scripts, `data/`, ffmpeg, `sfx-gaps.zip`). Setup only prints a note when the
  files differ. There are two sets, `files` (from the Xbox 360's Epilogue) and `ps3_files`; `files.json` in the game folder says which one was installed (`epilogue`). **Renew it when the converter changes:** `python tools/setup.py install --game DIR --files assets/packages`, try it in the game, then
  `python tools/build_release.py expected DIR`; the same again with the PS3's package as `--files`. It refuses an installation from another converter.
* Another ffmpeg gives other bytes. Against the full build of 9.0.2: samples differ by 1 at most (60 files), Ogg quality by 0.02 dB at most (39 files), same lengths.
* About 2 minutes with 16 threads. Memory: about 1 GB all the time (object maps, sounds), 2.2 GB for a moment while the largest entry of the world (174 MB) is put together.

## Why ffmpeg is built like this

Ready-made ones are 100 to 230 MB and use other code on other processors. The script takes a fixed compiler (llvm-mingw) and fixed sources, all checked by SHA-256, so it gives the
same bytes every time (two builds in different folders compared, one computer; `converter_id` in `setup.py` depends on it). It runs on Linux because ffmpeg's build wants a Unix shell and make, which Windows does not have; the compiler still makes a Windows program. "ubuntu-22.04" in
its name is the oldest system that this compiler runs on, not what is built.

## Checked

The packed release, unpacked into a folder with spaces and an accent, with only Windows in the PATH, through the window, into a copy of the game folder: with package and
disc image (Setup read the disc for the whispers then), all hashes as expected. Refusals: other mod's DLL that loads no `.asi`, wrong package, wrong folder, game running. Repair, uninstall with and without changed settings, Setup ended by
force. The result starts the Epilogue on GOG.

Improvements alone (GOG): menu, new game, opening cutscene skipped, then normal play, clean exit; not looked at beyond that.
A fresh clone builds the release with the workflow's Windows steps (ffmpeg.exe copied in); the workflow runs on GitHub, also for a tag (v1.0.0-rc1; the pre-release mark came later and is not tried).

2026-12-27, packed release, folders linked to the game's files: every way between nothing, improvements and Epilogue, each also without the package; update with the same and with another result of the
converter, damaged files, loader gone, uninstall (folder as before), leftovers. The window: presets, both questions with yes and no. Both unlock settings without the Epilogue: applied according to the log
(GOG, clean exit), not looked at in the menus.

**Not checked:** a computer without Visual Studio, Python or the DirectX of the game (`d3dx9_39.dll`, 32-bit, is needed for the shaders; the game needs it as well); another
processor; a game folder that needs administrator rights; Windows 10; installing over a mod folder from `install_pc.py`.
