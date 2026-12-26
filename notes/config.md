# unsealed.ini, borderless window, launcher (2026-12-23)
Template `src/unsealed.ini`; `tools/install_pc.py` copies it to the game folder unless there is one. No file = everything off (tests).
`pctest.py --ini "Section.Key=1,.."` writes one for a run.

* **[Launcher] Skip** (`src/launcher/d3d9.cpp`): `Launcher\Launcher.exe` only imports Direct3DCreate9 from d3d9.dll, so a proxy in the
  Launcher folder is loaded first. It replaces the entry point: start the game exe with /fullscreen, exit. Off or no game exe: normal launcher.
* **[Display] DisplayMode** (`display.cpp`): fullscreen, borderless, windowed. The engine has a windowed mode, but always ends its command line with
  "/fullScreen:on" (0x402547); the text becomes ":off". windowed = the engine's window with a title bar, centred; borderless = the window functions
  (IAT) give a popup window as large as the monitor (a smaller resolution is stretched). The launcher sets the resolution (needs Skip=0).
* **[Startup] SkipLogo** (`cutscene.cpp`; off by default, `pctest.py` turns it on): the logo is a movie played before the worlds are loaded
  (0x93D490). The game has no option for it: the only condition is the flag for the whole start menu ([0xF0E828]+2 bit 1). If the file is missing the
  game goes on at once, so the name (0x928FA0, call 0x93D558) is changed to one that does not exist.
* **[Menu] FastTransitions** (`menuspeed.cpp`; off by default): the pages of the main menu close at once. Our own addition, see "Fast menu".
* **[Cutscenes] HoldToSkip, SkipKey** (`cutscene.cpp`): hold jump (button 0 of any device) or SkipKey for 0.5 s. Our own addition, see "Skipping a
  cutscene". Works in the main game too, **hardly tested there**.
* **[Steam] Overlay** (`steam.cpp`; off by default, 2026-12-25): Steam's app data for 19980 has `extended/disableoverlay = 1` (`appcache/appinfo/appinfo_a1.vdf`). Steam still loads
  gameoverlayrenderer.dll into the game; it hooks D3D9 and logs "Asking Steam to start the overlay ui" (`Steam/logs/gameoverlay_renderer.txt`), but the program is not started. The DLL
  starts `gameoverlayui64.exe -pid .. -steampid .. -manuallyclearframes 0 -gameid 19980` itself, 4 s after the window is there.
  Steam uses the same arguments in the same order (read from the running overlay of another game). What `manuallyclearframes` does is a guess: the overlay clears the
  picture itself, for games that do not redraw all of it (Steam's app data has a key `overlaymanuallyclearscreen`).
  Seen on Steam: pop-up in the menu, Shift+Tab opens and closes the overlay (program started by a script then), started and ended by the DLL, nothing with 0.
  **Not tested:** during play, controller, screenshots, full screen and borderless. An old forum post says that Shift+Tab can leave the controls dead.
* **[Extras] UnlockOutfits** (`bonus.cpp`, InstallOutfits; off by default): all outfits of the skins menu. "Is it unlocked?" (0x6CA7E0, asked only by that menu) is
  answered with yes, nothing is written to the save. Works in the main game too. More than the 360 does: the TU unlocks only the two prototypes (aa308000, ae5a8004), when
  the Epilogue is installed (read in code: it does not ask whether it was finished); on PC they are the reward for 1001 light seeds. Checked in the game by the user (2026-12-25).
* The save thread is busy at start-up, so after a switch the list is asked for again every frame until it is free (`ListReady`).

## Fast menu (2026-12-26, `menuspeed.cpp`)
* Every page of the main menu has a film: opening, a part that repeats, ending. PreGameMenuHandler: films at +0xAC, "playing" flags at +0xF4, 18 of each. A press handler calls
  0x416710 (all films: leave the repeating part), and the page's state goes on only when its flag is 0. The film's event clears it (0x6C5770, kinds 3 to 6).
* Films take commands: 0 play (0x416440), 3 stop (0x4164E0), 5 stop and forget (0x4163F0: kind 5 also clears the film's pointer, read), 6 leave the repeating part (0x416710).
  The setting sends 3 instead of 6, as the start screen's state does itself when it has to leave early (0x6CC572).
* Measured on GOG, from the press to the next page: 1.5 to 2.0 s without the setting, 0.03 to 0.08 s with it.
* Seen on Steam and GOG, exit code 0: Load page and a save of each game, quit to the menu, Bonus content and its pop-up, Options > Display, Extras, New game. GOG without the Epilogue's files: Options and
  back. Not tested: controller, the other pages of Options and Extras, the film that starts when nobody touches the menu.
* The opening is unchanged: 1.5 to 2.0 s in which the page takes no input (menu +0x3C is set). Whether a film can start at its repeating part was not looked at.

## Hidden settings
They work in any `unsealed.ini`, but are left out of the template and the README on purpose. Add the section and the key by hand, or pass `--ini "Section.Key=1"` to `pctest.py`.

| Setting | When missing | Effect |
|---|---|---|
| `[Menu] EpilogueSaves` | 0 | for development (`bonus.cpp`, g_shortcut): opens the Epilogue's list of saves at once, at the start and after "Quit to main menu" in the Epilogue. It presses the start screen and Load game with the Epilogue selected. "Back" leads to the main menu. Makes tests much shorter: Enter at 13 s and 19 s loads the newest save. Was in the template until 2026-12-26, so an older `unsealed.ini` can still have it on |
| `[Credits] PCPort` | 1 | our entry in the Epilogue's credits (`credits.cpp`); 0 leaves it out |

Switches that are only for tests are environment variables, see `notes/testing.md`.

## Mouse cursor of a page
The cursor is a widget (95c5c793) that each page attaches to its menu when it opens (`MenuModel_AttachCursor` 0xABF110) and detaches when it closes
(0xABEF70). Model vtable: +0x24 open, +0x28 close, +0x3c press, +0x60 bind. The Bonus content page did not have open/close.
**+0x64 takes no argument:** a hook with one there broke the stack when the menus are freed, a crash on every quit (fixed 2026-12-23). Always end a test
run with a normal quit (`pctest.py --quit`, exit code 0).

## Skipping a cutscene (2026-12-25, `cutscene.cpp`)
* To work on the main game (POP0WORLD): `notes/cutscene_skip_main_game.md`.
* A cutscene is a Scene (18b8c0de, nested in an entity) with +0x7a set; state +0x68: 3 playing, 4 releasing the actors, 5 ended. Fights, spawns,
  positions, autosaves and credits are clips on its timeline, and intro, fight and outro are often one scene. Both ways of the engine to cut it
  short leave clips out (0x8B4420 abort, 0x8D7AD0 jump to a checkpoint).
* So nothing is cut: TimeMgr +0x1c (base speed, 1) is raised for the frame's clock update, up to 30 times, at most 0.5 s of game time a frame. Only
  while a PlayerActor has a running ActingClip (the scene moves the Prince), or another actor has one that was started together with a CameraClip
  (a shot without him, 2026-12-26), i.e. not in the fight, and not while a PopCreditsClip runs. A gap of up
  to 0.3 s is a change of checkpoint.
* Sounds play in real time. Speech (sounds with a subtitle) and sounds a clip waits for (SoundPlayClip without +0xc6) are stopped (0x8F20A0).
* Subtitles have their own queue in real time (page 71665929 +0xb4, ring at +0x50). What the game does when it cuts speech off (0x7C5770) only
  shortens the waiting lines to the time for reading; they still come one after another. The entries are set to 2 = done, the widget's update
  (0x7C35F0) then removes them and hides the box.
* Videos (VideoClip 3811e504, main game only; movie +0xa0) play in real time. Stopping the movie (0x4163F0) is enough: the engine's callback 0x93A0A0
  ends the clip as after a normal end. The part of the scene it belongs to still lasts as long as before, with a blank picture; until the clip
  goes from state 4 to 5 that is sped up as well.
* A key still held when the Prince comes back into the same scene goes on skipping at once (`g_carry`).
* Tests: `UNSEALED_TEST_SKIP=ms` holds the key from that long after the start, `UNSEALED_TEST_SCENE=seconds:entity` starts that entity's scene.
* Autosave events of a scene (AutoSaveCheckPointEvent 89febc19, handler 0x8F8990) arrive after a skip as they do without one. Event +0x10 is the
  kind: 0 keeps the state in memory only (a checkpoint), 1 also writes AUTOSAV to disk. Both make a SaveToMemoryRequest; its callback 0x8F8AA0
  writes the file only if the request got a save slot (+0x18), which only kind 1 does.
  **The two scene events of the Epilogue (CheckpointPlatform d3f90b94, Fight_End c4b5cf8b) are kind 0, so no file is right** (an earlier note
  called this a bug). All 57 events of the Epilogue's data are the same in the 360 data and in ours: 52 of kind 0, 5 of kind 1 (areas 1, 3, 5, 7, 9);
  real saves of all five areas exist. The bytes 60 12 1a 9e after an event are the class id of EntityDescriptor, left unswapped by the
  conversion; its reader (0x473CA0) skips them, so they do no harm.
