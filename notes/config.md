# unsealed.ini, borderless window, launcher (2026-12-23)
Template `src/unsealed.ini`; `tools/install_pc.py` copies it to the game folder unless there is one. No file = everything off (tests).
`pctest.py --ini "Section.Key=1,.."` writes one for a run.

* **[Launcher] Skip** (`src/launcher/d3d9.cpp`): `Launcher\Launcher.exe` only imports Direct3DCreate9 from d3d9.dll, so a proxy in the
  Launcher folder is loaded first. It replaces the entry point: start the game exe with /fullscreen, exit. Off or no game exe: normal launcher.
* **[Display] DisplayMode** (`display.cpp`): fullscreen, borderless, windowed. The engine has a windowed mode, but always ends its command line with
  "/fullScreen:on" (0x402547); the code is given a text with ":off" instead. windowed = the engine's window with a title bar, centred; borderless = the window functions
  (IAT) give a popup window as large as the monitor (a smaller resolution is stretched), or with ForceExactResolution=1 as large as the resolution.
  CenterWindow=0: top left corner of the monitor (windowed: of its work area) instead of the middle.
* **[Display] PauseInBackground** (`display.cpp`; on by default, 2026-12-26): borderless and windowed stop and are silent while another window is in front, as full screen does.
  The main loop (0x8460F0) compares GetForegroundWindow with the game's window [0xF0E810]; if they differ and bit 0x40 of [0xF0E828]+2 is set, it stops the sound (0x8461A2) and only
  sleeps, 10 ms at a time. The bit is the engine's switch `/allowpause` (0x8741C0), on from the constructor (0x84D7D0). The handler of `/fullScreen` (0x4B9C10) copies its own value
  into it, so our ":off" cleared it at the start. Now the text is "/fullScreen:off /allowpause:on". The loop does not ask what is running, so cutscenes and loading screens stop too, as in
  full screen (read in code).
  Measured on GOG in the Epilogue's opening, another window in front for 6 to 8 s, exit code 0: full screen: bit set, no frames, sound level 0; borderless before: bit clear, 60 frames a
  second, sound goes on; borderless now: as full screen, both go on afterwards. Not tested: Steam (same code), windowed, a loading screen.
* **[Display] KeepUIShape** (`pageshape.cpp`; on by default): menus, HUD and subtitles are not stretched, see "Aspect ratio".
* **[Display] MaxFPS** (`framelimit.cpp`; off by default, 2026-12-27): highest frame rate, 20 to 1000. Our own addition, see "Frame rate".
* **[Display] FixHighFPS** (`framesteps.cpp`; on by default, 2027-01-01): movements that count frames run as at 30 fps. Our own addition, see "Movements that count frames".
* **[Display] AnisotropicFiltering** (`texfilter.cpp`; off by default, 2026-12-27): 2, 4, 8 or 16. Our own addition, see "Frame rate and texture filter".
* **[Effects] DepthOfField, Bloom, RadialBlur, EdgeLines, Vignette, Outlines, AssassinFilter** (`posteffects.cpp`; all as in the game by default, 2026-12-28): effects of the picture off, and an unused one on.
  Our own addition, see "Post effects".
* **[Display] FOVScale** (`fov.cpp`; 100 = off by default, 2026-12-27): field of view, 50 to 200 percent. Our own addition, see "Field of view".
* **[Display] DrawDistance** (`drawdistance.cpp`; 100 = off by default, 2026-12-30): how far away grass, smaller objects and detailed models are drawn, 100 to 1000 percent. Our own addition, see "Draw distance".
* **[Display] ShadowResolution** (`shadows.cpp`; 1024 = off by default, 2026-12-30): size of the shadow maps, 1024, 2048 or 4096. Our own addition, see "Shadows".
* **[Engine]** (`enginecfg.cpp`): the launcher's settings, see "Engine settings".
* **[Troubleshooting] Log** (`log.cpp`; on by default, also without the file, 2026-12-30): 0 = `unsealed.log` has only the first line with the version, a note that logging is off, and crashes; the
  crash dumps are written as before. A matter of taste, not of speed: a line takes about 5 microseconds (the same code in a test program, 20000 lines), a session of 35 to 53 s has 400 to 550 lines, at
  most 172 in a second while loading. That is why there are no levels. Not measured: Steam Deck, slow drives, the work of collecting what is logged.
  Seen on Steam: with 0 two lines after a normal exit; with UNSEALED_TEST_CRASH the crash is in the log and the dump is written, with some lines of other threads in between. GOG not run.
* **[Startup] SkipLogo** (`cutscene.cpp`; off by default, `pctest.py` turns it on): the logo is a movie played before the worlds are loaded
  (0x93D490). The game has no option for it: the only condition is the flag for the whole start menu ([0xF0E828]+2 bit 1). If the file is missing the
  game goes on at once, so the name (0x928FA0, call 0x93D558) is changed to one that does not exist.
  **Black picture at the start (issue 24, 2027-01-02, always on).** A key or button during the logo ends it: 0x90E9D0, in every frame, sends the movie (+0x4c of the StartupVideoManager) the command to stop
  (0x4163F0). The player deletes a movie that is over (0x4548F0), and +0x4c is only cleared when the movie's last event is handled (0x93D5D0). A press in between writes into freed memory on one of the job threads. The game
  does not end then: the main thread waits for the frame for ever. With SkipLogo the movie is over before the first frame, so a press that is there in the first frames is enough. Without it the gap is only at the end of the logo (read in code).
  Now the command is only sent while the movie is still in the player's list ([player]+0x20), under the lock under which the player deletes it (+4).
  Seen on Steam in a window: with SkipLogo and a stand-in controller that presses buttons quickly all 5 starts hung, with Enter, Space, and E 2 of 4, with mouse buttons none of 4, with an idle controller none of 3;
  without SkipLogo none of 4. With the fix none of 13 starts, in the log "it was over already" where it would have hung, exit code 0 in the two that were closed, and the logo can still be skipped.
  **Not tested:** GOG (the pattern matches), full screen, a real controller. That the reporter's hang is this one is a guess: their settings and log are not known.
* **[Menu] FastTransitions** (`menuspeed.cpp`; off by default): 1 = the pages of the main menu close at once, 2 = they open at once too. Our own addition, see "Fast menu".
* **Controllers connected after the start** (`hotplug.cpp`; always on, 2027-01-01): they get their buttons as if they had been there from the start. Our own fix, see `controller.md`.
* **[Controller] ButtonIcons** (`buttons.cpp`; empty = off by default, 2026-12-27): PlayStation or other icons for the controller's buttons. Our own addition, see "Button icons".
* **[Controller] ButtonPrompts** (`buttons.cpp`, 2027-01-01): `controller` = the controller's buttons in place of the PC's icons for the actions, as on the 360; `auto` (the default in the ini, `lastdevice.cpp`, 2027-01-02) = they follow the device used last; `original`, empty, missing or unknown = the game's own. Until 2027-01-02, before any release, these were 1, 2, and 0. See "Button icons".
* **[Controller] ControllerView** (`controllerview.cpp`; off by default, 2027-01-01): a picture of the controller instead of the list in Controls > Xbox 360 Controller, as on the consoles. Our own addition, see `controller.md`.
* **[Cutscenes] HoldToSkip, SkipKey** (`cutscene.cpp`): hold jump (button 0 of any device) or SkipKey for 0.5 s. Our own addition, see "Skipping a
  cutscene". Works in the main game too, **hardly tested there**.
* **[Trainer] OneHitKill** (`onehitkill.cpp`; off by default, 2026-12-31): cheat, enemies die in one hit. Our own addition, see "One hit kill".
* **[Trainer] NoDamage** (`fightcheats.cpp`; off by default, 2026-12-31): cheat, the Prince is never wounded. Our own addition, see "No damage".
* **[Trainer] ElikaNeverDown** (`fightcheats.cpp`; off by default, 2026-12-31): cheat, Elika does not stay on the ground. Our own addition, see "Elika never goes down".
* **[Trainer] NoclipKey** (`noclip.cpp`; empty = off by default, 2026-12-31): cheat, a key lets the Prince fly through walls. Our own addition, see "Noclip".
* **[Steam] Overlay** (`steam.cpp`; off by default, 2026-12-25): Steam's app data for 19980 has `extended/disableoverlay = 1` (`appcache/appinfo/appinfo_a1.vdf`). Steam still loads
  gameoverlayrenderer.dll into the game; it hooks D3D9 and logs "Asking Steam to start the overlay ui" (`Steam/logs/gameoverlay_renderer.txt`), but the program is not started. The DLL
  starts `gameoverlayui64.exe -pid .. -steampid .. -manuallyclearframes 0 -gameid 19980` itself, 4 s after the window is there.
  Steam uses the same arguments in the same order (read from the running overlay of another game). What `manuallyclearframes` does is a guess: the overlay clears the
  picture itself, for games that do not redraw all of it (Steam's app data has a key `overlaymanuallyclearscreen`).
  Seen on Steam: pop-up in the menu, Shift+Tab opens and closes the overlay (program started by a script then), started and ended by the DLL, nothing with 0.
  **Controls after closing it** (2026-12-26, seen on Steam in a window): the game was dead until the window lost and got the focus. Its window procedure (0x4015D0) handles WM_CAPTURECHANGED like
  WM_KILLFOCUS (0x401726: 0x401130(0), the input manager's +0xC0 and the devices' window become 0) and only WM_SETFOCUS switches the input on again; the overlay lets go of the mouse when it closes.
  The game never captures the mouse itself, so the check is skipped (one byte, only with Overlay=1). After that: closed with Shift+Tab and with Esc, W and Esc work at once, no key stays held.
  The game also reads the shortcut before the overlay is open, so Tab of Shift+Tab opens the map. Left as it is: the shortcut can be changed in Steam, and following it is not worth the code.
  Steamworks is not needed: the renderer in the game even exports `SteamOverlayIsUsingKeyboard` (true while open and 0.4 s longer), and gives the game an empty keyboard meanwhile.
  Guess: moving the window by its title bar in windowed mode may switch the input off in the same way (not tried).
  Test without Steam's Play: `UNSEALED_TEST_OVERLAY=<Steam>\GameOverlayRenderer.dll`. **Not tested:** controller, screenshots.
  **Wrong colours in full screen (open, 2026-12-26):** on Steam at 2560 x 1440 the picture changes in one step when the overlay's program starts, and stays so: the title's dark parts turn black
  (0 % black pixels before, about 40 % after, in three runs), a desert save looks washed out. Not with Overlay=0, not in borderless, and not on GOG in full screen with the overlay.
  Discord's overlay (`discordhook.dll`) was in the Steam game in every one of these runs and not in the GOG game, and without Discord the colours stay right (tried by the user): the two overlays together cause it. How is not known.
  NVIDIA's `nvppe.dll` is loaded in the good runs too.
  **Xbox controller, Home button (2026-12-28, tried by the user):** the same as the Steam Controller below: the overlay does not show, Shift+Tab does. The state of Setup's fix was not noted.
  **Steam button of a controller (2026-12-27, Steam Controller; cause known, no fix in the mod, but in Setup):** does not show the overlay, Shift+Tab does. Seen in Steam's logs: Steam gets the button; in Big Picture its script opens the menu in
  the overlay's window of this game (`webhelper_js.txt`: onGlobalMenuButtonDown gamepadoverlay_uid<our overlay's pid>), so the player hears it, but `gameoverlay_ui.txt` has no "Overlay enable requested". With
  another game the overlay's windows become visible at that moment. The script then calls `SteamClient.Overlay.SetOverlayState` (read in Steam's script). Guess: the client drops that call because of
  `disableoverlay` (it also starts the game with `SteamNoOverlayUI=1`); Shift+Tab is handled by the renderer in the game.
  Where Steam decides (read in steamclient64.dll, BIsAppOverlayEnabled): `extended/disableoverlay = 1` of the app data forces "off", the player's per-game option (`OverlayAppEnable`) cannot turn it on again.
  The app data is cached in `appcache/appinfo/appinfo_a1.vdf`; each entry starts with the SHA-1 of the rest of it. With the value set to 0 there (Steam closed, hash renewed) the Steam button works on the Steam version, in Big Picture too (tried by the user, 2026-12-27, Overlay=1).
  Setup's "Fix Steam overlay..." does this (`tools/steam_overlay.py`, see `installer.md`). The file is always `a1` for this game: the name is a hash of the app id (format: github.com/xPaw/SteamAppInfo; right for all 2300
  apps of one cache). The CRCs in the header do not cover the entries. Steam's file is read only when Steam starts (`logs/appinfo_log.txt`: ThreadedReadShards).
  How long it lasts: Steam compares its number and hash of the entry with the server's and downloads it when they differ (guess from the log); the game's entry last changed in November 2026 or a little before.
  **Not checked:** that the value survives such a comparison of all apps ("Apps changed: force all" in the log).
  Started by Steam (value 0) the overlay has the same arguments as ours; its parent is steam.exe and it lacks the game's variables (`SteamAppId` is empty, no `SteamNoOverlayUI`). `SteamNoOverlayUI` is no switch we
  could change: Steam's client sets it, and no other of 98 programs and DLLs of Steam contains the name (the renderer knows only `SteamNoOverlayUIDrawing`, another variable, not set here). Guess: with the value 1
  CSteamEngine::CheckForOverlayInstancesNeeded leaves early and Steam never records that the game has an overlay, so the call to show it finds none.
  The launch option `cmd /c "set SteamNoOverlayUI=&& %command%"` does not work (tried by the user, 2026-12-27, also with `=0`): gameoverlayrenderer.dll is then not in the game (our log), and without its XInput
  hooks the Steam Controller does nothing. Guess: Steam loads it into cmd.exe and it does not get from there into the game. So this says nothing about the variable itself.
  **Linux** (2026-12-27, `steamlinux.cpp`): as on Windows, the renderer is in the game although the overlay is switched off (`gameoverlayrenderer.so`, `steamoverlayvulkanlayer.so`, `SteamNoOverlayUI=1`; read on a Steam Deck in
  Desktop Mode), and only `gameoverlayui` is missing. Another game's has the arguments `-pid .. -steampid .. -manuallyclearframes 0 -gameid ..`, all Linux process ids. Started by hand from a terminal with the wrong Steam process (there
  are two named `steam`) and without Steam's container it crashed at once (twice), and the game then had to be started again; with the right one, in Steam's container and with its variables, the overlay works (tried by the user). The Steam button
  seems to work too, without the change of Steam's data (the user's impression; on Windows it does not).
  The mod does the same from inside the game: `/bin/bash` through CreateProcess, then Valve's `steam-runtime-launch-client --alongside-steam`, because the game's container cannot enter Steam's. Output in `unsealed\logs\overlay.log`. Not in Game
  Mode (`XDG_CURRENT_DESKTOP=gamescope`, seen in the Deck's `overlay.log`): Steam has another overlay there.
  On the Deck two processes are named `steam`, both with the exe `steamrt64/steam`: an outer one, which the game belongs to, and the client itself in a container. Only with the variables and the container of the second one does the overlay
  program work, with the first it crashes (`gameoverlayui.so + 0x343f51`; the dump shows none of the container's variables and SteamOS's own libraries). The script takes the `steam` that is in another container than the outer one.
  Tries on the Deck (2026-12-27):
  1. Nothing happened, `overlay.log` empty. Cause (read in Valve's Wine source, `fork_and_exec` in `dlls/ntdll/unix/process.c`): Proton 11 starts Linux programs without the variables that the game sets, and the script was in one; Proton 10 and 11
     also close the output of a program that a windowed one starts. Now the script is an argument and opens its log itself.
  2. The script ran and Valve's service answered, but it took the outer `steam`: the crash above.
  3. With the choice described above the overlay works in Desktop Mode (seen by the user; the log of that session was not kept, each start replaces `overlay.log`).

  Checked with stand-ins for Steam, its renderer and the overlay program: the choice of the process in Ubuntu with real containers (two processes as on the Deck, the client not below the outer one, the game below the client, a single Steam, an unrelated
  Steam beside it); the way from a windowed program in Debian's Wine 10 with Valve's launcher service (normal, an overlay that crashes, one that runs already, no service, no Steam, Game Mode).
  **As a non-Steam game (2026-12-27):** the Steam exe refuses ("Application load error P:0000065432", tried by the user). The GOG exe works, Steam starts its overlay itself (2 s after the game) and the Steam button
  opens it (tried by the user), but without the mod the controls are dead afterwards: the WM_CAPTURECHANGED fault above, same address in the GOG exe. Checked on GOG by sending that message to the window: input
  manager +0xC0/+0xC1 go from 1 to 0 with Overlay=0 and stay 1 with Overlay=1. The mod with Overlay=1 and Steam's own overlay on GOG: Steam button and controls work, in Big Picture too (tried by the user).
  **Controller not recognised (2026-12-27, not our fault):** the game saw two connected pads in XInput slots 0 and 1 (read from its memory), both virtual ones of Steam without a controller behind them; the real one
  was in slot 2 (`Steam/logs/controller.txt`: "reserving XInput slot"). The menu seems to take the first connected pad (read in code, 0xABAEF0). Steam restarted and a layout with gamepad buttons chosen: works
  (tried by the user). Some community layouts for this game send only keys.
* **[Extras] UnlockSkins** (`bonus.cpp`, InstallSkins; off by default): all skins of the Skin Manager. "Is it unlocked?" (0x6CA7E0, asked only by that menu) is
  answered with yes, nothing is written to the save. Works in the main game too. More than the 360 does: the TU unlocks only the two prototypes (aa308000, ae5a8004), when
  the Epilogue is installed (read in code: it does not ask whether it was finished); on PC they are the reward for 1001 light seeds. Checked in the game by the user (2026-12-25).
* **[Extras] UnlockArtworks** (`bonus.cpp`, InstallArtworks; off by default, 2026-12-26): all five parts of Extras > Art gallery. The page's list is filled by 0x6D8270, which reads one flag of the
  profile per part (+0x34..+0x38 of the player's data, or +0x37F..+0x382 and +0x37D of the settings object) and jumps to "Locked" if it is 0; the jump (+0x11B) is removed, the flags are not written.
  Read in code: nothing else asks them to lock something, and the TU has the function unchanged (8265DF80), so it is our own addition.
  Seen on GOG with an empty profile: 0 = all locked; 1 = all "Available", pictures of Ruined Citadel and Desert and Temple open and can be turned over, exit code 0, the profile afterwards is the same
  as with 0. Not tested: Steam (same bytes in its exe), the three parts in between.
* The save thread is busy at start-up, so after a switch the list is asked for again every frame until it is free (`ListReady`).

## Engine settings (2026-12-26, `enginecfg.cpp`)
The launcher writes them to `HKCU\Software\Ubisoft\Prince of Persia\1.0\Engine`. The game never writes there and has no option for the resolution (the exe's only RegSetValueExA, 0x8B312A,
writes the profile under `Game`). It reads each value with 0x846850 (name, default, min, max, what to do outside of that): 0x401920 at the start, 0x401310 the language. The hook there looks
in `[Engine]` first; missing, empty or not a whole number = the registry. It also works when the registry key does not exist (a game that was never started with the launcher). Meanings, read in code:

| Value | Meaning |
|---|---|
| ScreenResolutionWidth, -Height | full screen: a mode the card does not have is replaced by a smaller one (0x4B2ED0); in a window any size goes |
| AspectRatioOverride | aspect * 100, 0 becomes 133 (0x401E3B). The launcher writes 177 for 1600 x 900. Empty in the ini: the screen's ratio if borderless stretches the picture, else, with width and height set there, width * 100 / height rounded down |
| VerticalSync | presentation interval: 1 = one, 0 = immediate |
| AlternateVerticalSync, -Threshold | only full screen, interval immediate and a card that reports the scan line (0x4E4913); threshold in percent of the height |
| Antialiasing | Direct3D's multisample type, that is the number of samples; not checked by the game, so a number the card lacks may fail |
| PostEffects | two switches: one at 0 or 1, one more at 0 (0x401CD6) |
| Shadows | only 0 or not 0 counts (0x4019F2); the launcher writes 2 |
| ParticleEffectNumber | clamped to 50..100 (0x401A0C) |
| DegradedTextures | leaves out the largest level of textures (0x496A67) |
| LNG_Language | 1 to 13; 1 English, 2 French, 3 Spanish, 5 German, 8 Italian, 13 Dutch (names of all 13: table at 0xD3C238). 13 sets the voices to English and only the texts to Dutch (0x401487) (0x401330: from Windows' language when missing) |

Seen on GOG (2026-12-26, start screen only, exit code 0): 1280 x 720 windowed in the corner, borderless at its exact size in the middle, borderless stretched to 2560 x 1440; French with
LNG_Language=2; the registry's 1600 x 900 with an empty key; "abc" refused. VerticalSync and ParticleEffectNumber were passed on (log), their effect was not looked at.
Aspect ratio with 1280 x 800 (log, before the change below): 160 when empty, 177 when set to that, the registry's with only the width set.

**Borderless on a screen of another shape (2026-12-27).** Seen by the user on a Steam Deck (1280 x 800): menus stretched to the whole screen with the settings left empty, right with 1280 x 800 set. The log shows a picture of 1280 x 720 in a
window of 1280 x 800. The launcher's first choice (0x406CD0, read in code) is the largest mode of at most 983,040 pixels on a wide screen, so not 1280 x 800, and it writes 177. That these values were in the Deck's registry is a guess.
Now the ratio is that of the screen whenever borderless stretches; the picture then has the right shape at any resolution, and KeepUIShape works from it. Seen on Steam's exe, title screen, 2560 x 1440: 1280 x 800 gives 177 and the
right shape; 1280 x 720 with 160 (the Deck's case, on a 16:9 screen) gives the page 10 % less height. On the Steam Deck with the resolution left empty (1280 x 720, 160): the menus look right (seen by the user).
Not tested: Steam, full screen, the other values, a missing registry key.

**First start on GOG** (read in the installer's files, not seen): `Launcher\regvs.cmd` writes 1280 x 768, ratio 166, Antialiasing 0. With `[Launcher] Skip=1` a new player keeps
that until they set `[Engine]` or open the launcher; borderless stretches it to the screen. The install script (`goggame-1207659109.script`) also names `HKCU\Software\Ubisoft\Prince of Persia`
with `deleteSubkeys`, and the player's profile is in there: save the key before installing GOG again.

**Aspect ratio.** The launcher (0x406500) writes width * 100 / height, rounded down. Only with the box "Widescreen" and a resolution of 4:3 or narrower it writes the desktop's ratio instead (178 if that is
4:3 or narrower too): a 4:3 picture that the monitor stretches. The game keeps ratio / 100 in 0xF2F144 and never compares it with the resolution, so a wrong value distorts the picture. With the right one:
* 3D: the camera takes it as its aspect (0x42567F), the vertical angle stays; a wider picture shows more at the sides. Seen at 4:3, 16:9 and 21:9 (1680 x 720) in the opening.
* Films, the menu's background too: keep their shape, black bars (0x4E792F). Seen at the same three.
* Menu pages: two layouts, one for ratios above 1.5 (0xAC3550), stretched to the window. "Press any key" has the right shape at 4:3 and 16:9 and is about 1.3 times too wide at 21:9 (measured). So 16:10 should be
  about 10 % too narrow (calculated).
* HUD, hints, subtitles, pause menu, loading screen: stretched the same way without KeepUIShape. Seen at 1680 x 720 (GOG, exit code 0): subtitle, a fight hint and the boss's health bar in the
  King's fight; Load page, loading screen, pause menu and its question. The mouse fits: clicks hit "Load game", the slot and "Quit to main menu", the cursor is drawn under the pointer.

**How a page is scaled** (read in code, Steam addresses). A page is laid out in its package's size, 1280 x 720 in the wide layout (read from the running game).
0xC39ED0 copies it to the canvas object [0xF456FC] +0x84 / +0x86. The widgets write quads into batches of 0xB68 bytes (vertices of 0x14 bytes at +4, page size at +0xB58 / +0xB5A). The
renderer 0xAC0EE0 multiplies every vertex once by window size / page size (0xAC1035 to 0xAC10BC). Widgets and texts (0xAC5E60, 0xABFBB0, 0xAC6B40) all fill such batches.
The mouse goes the other way: window to page in 0xAB8D10, page to window (the game moves the pointer) in 0xAB8D80.

**KeepUIShape** (2026-12-26, `pageshape.cpp`). The page goes into the middle of the window at its own ratio: the scaling loop and both mouse functions use the same factor. Nothing changes when
page and picture have the same ratio (within 1 %). The 4:3 page is treated alike, so 5:4 is corrected by 6 %. At 5:4 the game's narrow layout is itself a 16:9 page between black
strips (1280 x 1024: 128 pixels each without the setting, 152 with it, seen); only the game without a menu fills the window.
* Backgrounds have to reach the window's edges. Only their outermost part is stretched (80 of 1280 units at each side, 40 of 720 above and below), more and more towards the edge; the middle
  keeps its shape, because the pause menu's light panel and the map's regions are painted into the background and belong under texts and markers. Stretched evenly, the regions lay beside
  their markers at 21:9 (seen). The strips need more corners than a batch holds, so such a batch is drawn from a copy.
* A background is a quad that spans the page in the stretched direction, or one that spans the other direction and begins at an edge: the map's painted layer goes from 0 to 1024 of 1280
  (seen in a log). Edge = within 8 units: the pause menu's backgrounds lie at 0 to 1280, 1 to 1281 and, on Controls, -1 to 1279.
* Seen on GOG, exit code 0. 1680 x 720: title, main menu, both Load pages, loading screen, pause menu, Options with Display, Sound, Combo list and Controls, a hint of the main game, hint and boss's
  health bar in the King's fight, subtitle, Save page, light seed counter, Bonus content, Extras with Art gallery, Skin manager and the main game's credits, the main game's map (a click selects the place under the pointer). 1280 x 800: Load page, loading screen, pause menu, "Exit game?" and quitting with the mouse, subtitle, hint, health bar, map. 1280 x 720: like KeepUIShape=0. 1280 x 1024: Load page, loading screen, pause menu, map.
  After the change of the backgrounds not looked at again: subtitle, the Display, Sound and Combo list pages, a hint of the main game; at 1280 x 800 the pause menu's question.
* Not tested: Steam, the Epilogue's credits, borderless with a stretched resolution. Not known: whether a widget follows a point of the 3D world
  (it would be off to the side), what the batches' own draw callbacks (+0xB54) do.

`pctest.py` saves every picture as 960 x 540: undo that before judging shapes.

## Frame rate and texture filter (2026-12-27)
* **The game's clock** (0x846430, engine object [0xF38694]; mode at +0) has four modes: 0 fixed step, 1 steps between set rates, 2 real time, 3 real time averaged over 15 frames.
  The game sets 3 (0x402F60; 3 read from the running game). Only 0 and 1 reach the engine's own limiter, a busy loop at 0x8464A4, so the game has no limit. A frame counts as 1/15 s at most (+0x2C).
* **MaxFPS** waits at the call 0x84643E, before the clock is read. GOG, windowed, opening of the Epilogue: 90 gives 90.0; 5 is refused.
* **Same movement at 60 and 164 fps** (GOG, Epilogue save of area 3, same key presses, three times each, position of every frame): run 6.39 and 6.41 to 6.42 m/s; running jump 1.23 m high,
  0.717 s in the air, 6.96 and 6.91 to 6.95 m far; fall to 8 m below 1.278 and 1.274 to 1.278 s. Key to take-off 0.127 and 0.101 to 0.106 s. Not tested: fights, wall runs, climbing, the main game. What does differ: "Movements that count frames".
* **A cap that is not the game's:** windowed on GOG it stays at 164 fps, with VerticalSync 0 and 1, at 1600 x 900 and 640 x 360. Steam, borderless at 2560 x 1440: 163. The main thread waits in NVIDIA's `nvd3dum.dll` then (sampled). A small
  Direct3D 9 window of our own made 8,160 fps on the same computer (61 with vsync, desktop at 60 Hz). So it is probably a driver setting for this game (guess).
* **Menus above 1000 fps** (`menuclock.cpp`; always on, a fault of the game): the menu manager's update (0xABA8B0) gives the pages the frame's time in whole milliseconds and drops the rest (0xABA9D2).
  Above 1000 fps that is 0: "Press any key", the pop-up of Bonus content and the loading screen never come to their end. Now the rest is kept for the next frame, so below 1000 fps the menus run up to their right speed too
  (at 165 fps 1 % quicker). Steam, full screen, 2560 x 1440, no limit, 1,300 to 2,500 fps in the menus: without the fix no "Press any key" (FastTransitions=0), no pop-up and an endless loading screen (2); with it a
  save of the main game and a new Epilogue game start, exit code 0. In a window the cap above hides the fault. Not tested: GOG (same code there, the pattern matches). The other such conversion (0x90F850) takes at least 1 ms.
* **Anisotropic filter:** already on in the game. The shaders' sampler states ask for it for most material textures, not for the goo and family 0x0D (word 0x2220111). The maximum is 4: a number in the
  world's graphics settings ([0xF30D34]+0x30), set for all samplers by 0x48C950 when a world is set up (0x490860), and kept in 0xF30744 for a reset of the device (0x487120).
* **[Display] AnisotropicFiltering** (`texfilter.cpp`; off by default): changes the number in both places, and gives samplers with that word the anisotropic filter too (the distortion effect's map has
  the same word). GOG: with 16 all samplers stay at 16 (read from the running game; changing only 0x487120 was undone half a second later).

## Movements that count frames (2027-01-01, `framesteps.cpp`, `cloth.cpp`, `pendulum.cpp`)
Found by Luis Teherán (LuisText), https://github.com/laymonage/pop-unsealed/issues/2, who allowed the use of his patches there. The code is our own, and the places marked * are our own finds.

* **The fault.** The game multiplies nearly everything by the frame's time (0xE44EAC), but some places take a whole step of 1/30 s as the least, or lose a fixed part per frame. The 360 runs at 30 fps, so it does not show there.
* **The rule.** s = 30 x the frame's seconds, at most 1, and from 0.98 on 1: then the original values stay, so nothing changes at 30 fps and below. A part k per frame becomes 1 - (1 - k)^s, an amount per frame is multiplied by s.
  The seconds are real ones (average of 15 frames, as the clock has it): in slow motion the 360 counts whole frames too. If the game's time of a frame is longer, as while a cutscene is skipped, that one counts.
* **Places** (GOG addresses; symbols `Step_*` in `tools/pcsig.py`):

| Place | What it is | Ran in a test |
|---|---|---|
| 632142 | camera, closes 33 % of the way per frame | everywhere |
| 5B4A9A | camera, 20 % | Epilogue, parts 3, 6, 7, and 15 |
| 6232EA | slide down a slope, least factor of the speed; not a per-frame step, see "The slide" | Epilogue, part 1 and the slide to the King |
| 5E501B (75 %), 61FC16 (20 %), 5E4E82* (20 %) | cameras, always the three together | Steam: from the first launch from an Energize plate on, later too |
| 5E7E8B* (7.5 %), 5E7EE8* (20 %) | cameras | Steam: for about a minute in the Ballroom |
| 743D6D, 742E2F | turning, least step; that they turn something is LuisText's description | Steam: once, for a moment, in the Ballroom |
| 7A4BEB | the same | no, only read in code |
| 8FE900* | SkinnedSoftBody, loose cloth (Elika's belt and sleeve, parts of the Prince and the Corrupted King): one step of 1/30 s in every frame, whatever its time is | everywhere |
| A81AB0* | PendulumBoneModifier (hair, straps, other loose cloth): counts frames in several places, one of them found by LuisText (A81FEF) | everywhere |

* **The slide** (6232EA, `Step_Slide`; corrected 2027-01-02). The speed down a slope is multiplied by 30 x the frame's seconds, at least 0.666 and at most 2. That is 1 at 30 fps, and 0.666 from 45 fps on: the original PC game slides at two thirds
  of the speed there. The 360 has the same code (TU 825BC508, read only). At first we took the 0.666 for a step per frame of a camera and scaled it by s, which made the slide slower the higher the frame rate was.
  Now the factor is 1 above 30 fps. Measured on the slide to the King (GOG, windowed, from x = -69 to -88, one run each, m/s):

| | 30 fps | 60 fps | 164 fps | limit 500 (about 420 reached) |
|---|---|---|---|---|
| FixHighFPS=0 | 7.9 | 5.3 | 5.3 | 5.3 |
| FixHighFPS=1, before | 7.9 | 3.9 | 1.5 | 0.6 |
| FixHighFPS=1, now | not run again | 7.8 | 7.8 | 7.8 |

  Not tested: Steam, slides of the main game, and whether the 360 reaches 7.8 m/s (not measured there). 743D6D, 742E2F, and 7A4BEB were read again: they are steps per frame.
* **Cloth and pendulums run in steps of 1/30 s**, and the frames in between show a pose between the last two steps (`cloth.cpp`, `pendulum.cpp`). At 30 fps and below the original code runs as it is.
  * The cloth (8FE900) ignores the time it is given and uses the constant 0.033333: 5.5 times too fast at 164 fps, 13 times at 400. Seen in the final cutscene: after the cut before "Go where you will." Elika's belt takes 0.7 s to rise
    at 30 fps, with the pendulum alone it was up in under 0.15 s at 164 and 400 fps and hardly moved afterwards. In the frames between two steps
    it is carried along with the character's matrix, its sewn-on edge (flag 1 at +0x94) is put onto the body's present pose, and the rest follows the edge along the links (+0x130).
    The first version kept each vertex's distance from the body's skinned mesh instead. That threw the Prince's scarf and coat up for about 1/30 s after the cut behind "You can't do this alone!" (seen by the user on Steam
    and in pictures every 33 ms at 164 fps on GOG; also with the cloth's fix alone, not with the pendulums' fix alone, and not at 30 fps).
    Corrected: no flick in the pictures at 60, 164, and 800 fps, and the belt after the other cut still moves as at 30 fps (164 and 400 fps). All 20 parts of the route passed at 164 fps, and the final
    cutscene without a limit ran to its end, exit code 0 (all on GOG).
    The flag +0x1F8 is not a restart of the cloth: it is set in most frames and only enters the cloth's place in the world again.
  * The pendulum (A81AB0) has a speed that is an angle per frame (A81FA7), a part of it lost per frame (A81FEF), and leaves out turns of less than 0.0005 radians in a frame (A8200F). Correcting these three one by one was tried first:
    the mean speed was right, but some bones nearly stood still (17 degrees per second instead of 44, 9 instead of 25, in the final cutscene at 400 fps). With whole steps they have 43 and 26.

* **Measured** (GOG, windowed, VerticalSync 0, save of the main game in the canyon, running).
  * Camera 632142, part of the way closed per frame (median of 250 to 1,300 frames): 0.330 at 30, 60, and 164 fps without the fix; with it 0.181 at 60 and 0.071 at 164, which is 0.33 per 1/30 s again.
  * Pendulum bones, turning speed in degrees per second, quantiles over the bones:

| | 25 % | 50 % | 75 % | 90 % | 100 % |
|---|---|---|---|---|---|
| 30 fps | 9 | 31 | 103 | 165 | 282 |
| 60 fps, without | 12 | 44 | 105 | 250 | 421 |
| 60 fps, with | 12 | 33 | 103 | 200 | 309 |
| 164 fps, without | 14 | 37 | 118 | 267 | 471 |
| 164 fps, with | 12 | 34 | 104 | 201 | 311 |

  * The table is from the first version, which corrected A81FEF and A81FA7 one by one.
  * Cost: none seen. Final cutscene without a limit, GOG, last minute: 476 fps in the median with the fix, 461 without.
  * The whole Epilogue (`route.py test epilogue all`, three times as fast, cutscenes skipped) at 164 fps with the fix: all 20 parts passed with the first version. With `cloth.cpp` and `pendulum.cpp` all 20 came to their end without a crash;
    parts 1, 16, 17, 18, 19, and 20 are known to have passed, the result of the others was not kept.
  * Final cutscene (d9d6ca85, GOG): pictures every 0.12 s from the cut on. The belt hangs, rises, and swings alike at 27, 29, and 30 fps and with the fix at 164 and 400. The user watched it too: looks a lot better.
* **The physics engine** (Havok 4.6.1; `physics.cpp`; step 0xA66A80, called once a frame at 0x93F5D9, GOG). The game steps it by the average of the last 500 frame times, at least 1/60 s and at most 1/20 s: right up to 60 fps, 2.7 times too
  fast at 164. With the fix the least step is half of the frame's time, which at 30 fps is the 1/60 s of the original. At 30 fps and below nothing changes, also not in slow motion.
  * The average starts as 500 frames of 1/30 s (constructor, 0xAABD58), and skipping a cutscene (ours) puts frames of up to 0.5 s into it. At 164 fps both took about 3 s to wear off, and after a skip at 30 fps the step was still 1/20 s.
    Now the average starts anew after both: for 500 frames each step is the frame's own time. With 30 frames, as at first, the slow ones right after a skip stayed in the average: 1.3 times too fast for 2 s at 430 fps.
  * Measured (GOG, windowed, slide to the King, one run each): seconds of physics per real second, after the cutscene had been skipped.

| | 30 fps | 60 fps | 164 fps | limit 500 (about 440 reached) |
|---|---|---|---|---|
| FixHighFPS=0 | 1.5 | not run | 2.7 (7.9 right after the skip) | not run |
| FixHighFPS=1 | 1.0 | 1.0 | 1.0 | 1.0 |

  * The 1.5 at 30 fps is only the skip's rest, without one it is 1. In the main game's desert, 164 fps with the fix, it was 1.0 too. `UNSEALED_TEST_STEPS=1` logs the seconds ("steps: physics").
  * With the final version (500 frames) 30, 164, and 500 were measured again: 1.0, also in the first 2 s after the skip. 60, and 45 and 120 (1.0 too), were measured with 30 frames.

  * **What physics moves: very little** (all `RigidBody` objects in the forges of the main game and the Epilogue were read, 2,984):

| Motion type in the file | Bodies | What they are |
|---|---|---|
| 2 (fixed, by the objects that have it) | 2,453 | level geometry, grips, helpers |
| 4, keyframed | 286 | doors, elevators, rotating towers, cups, beams, the rising goo of the Hammam |
| 0, free | 245 | 182 swords of one enemy (`ACT_monster_x_sword*`), 63 swarm traps (`TRP_Swarm`) |

  * Keyframed bodies are not moved by physics, by the code: the game puts them at the place of their object (0x8BA690), and their speed is set to 0 when they become keyframed (0x8B09A0). So elevators and platforms should not depend on the step.
    None was watched while it moved.
  * The swarm traps can kill the Prince. They have a character controller of their own (`CharacterComponent`, `BhvSwarm`), so it is a guess that their body only follows it. None was met in the game: neither the canyon nor the temple save of the
    main game gets to one by teleporting, and the Epilogue has none.
  * Bodies get a speed from the game in 0x68B1F0 and 0x7C3CC0 (something that is let go of and flies on; which objects was not looked at). `GroupFractureComponent`, `PidControllerAction`, and `PhysicsImpulseClip`, which push bodies too,
    are in the exe but in no object of any forge (searched by class id).
  * Nothing else reads the step: the constant 1/60 is used only there, and the game's own forces use the frame's real time (0xA754AB).
  * Seen in the Epilogue with a temporary probe (parts 1, 2, 5 to 10, 18, and 20 of the route): at most two bodies that are not fixed, in and around the Hammam, keyframed and never moving. In the main game none in the desert or at the temple.
    So no difference on the screen is known, and no problem with movement that came from the step.
  * Route of the Epilogue at 164 fps (`--speed 3 --fastfights`): parts 1 and 20 passed with the final version, 7 and 18 with the one that started the average anew for 30 frames, 2, 5, 6, and 8 to 10 with the one before, which did not. The others were not run.
  * Not tested: Steam, a soldier's swords coming loose, swarm traps, and moving platforms of the main game.
* **Other places that take 30 x the frame's time** were read (2027-01-02) and are right as they are, without a least step: 6389D7 (time left of an action), 922722, 94BC71, 94BCD4, 94C609 (close 20 % of the way per 1/30 s).
* **Open: PhysicReaderBoneModifier** (A74350, GOG; read in code) averages the speed of a bone over its last 10 frames, so above 30 fps over a shorter time. The speed itself is right (movement x frame rate, 0xE44FB0), and it does not use the
  physics engine's step. The Hunter, the Alchemist, the Concubine, the Warrior (`Big_Diffense`), the `Guard`, and `GFX_VelocityBone` have one. What uses the value, and whether a difference can be seen, is not known.
* **Left alone on purpose:**
  * 6BC53B and 6BC56C are the meter of the struggles (button mashing, `src/fight/struggle.cpp`). Part 18 of the Epilogue needs the same number of steps of the meter at 30 and at 164 fps (47 and 45 for three won struggles), so it does not depend
    on the frame rate there. With the step scaled by s the Prince lost every attack at 164 fps.
  * 8B19DA, 8B1A43, and 8B1BB7 lose a part per frame, but belong to RopeComponent, and no forge of the main game or the Epilogue has one. The same goes for RotationConstraintModifier (8C85EF). Of HingeBoneModifier (97A46B, 97A59B, 97A6B2) there is one,
    in Jade's skin; it never ran with Jade on the screen.
  * 9D4B09 (AntiGravityAction): a force on a physics object that holds it up, meant to bob. Not used: only the engine's creation of a class by its id makes one (read in code), and the id (966DCA55) is in no object of any
    forge. It never ran in a test either.
  * 860250 picks one of two animations and closes 80 % per call, too quick to matter.
* **Steam:** played by the user for about 17 minutes, full screen without a limit, 400 fps in the median, with the power plates of the Ballroom, the Garden and Tunnel, and the Hammam. Counted with `UNSEALED_TEST_STEPS=1`, not measured.
  That was before `cloth.cpp` and `pendulum.cpp`.
* The cloth and the pendulums on Steam: the final cutscene was watched there by the user with the first version of the cloth (good apart from the flick above).
* Not tested: slow motion, 7A4BEB, the yellow plates of the main game, and the corrected cloth on Steam.

## Post effects (2026-12-28, `posteffects.cpp`)
* **Where they are** (read in code, Steam addresses). A frame's post effects come from one settings object. Each effect is a block of it (class, then the switch at +4, then its values). They are drawn in a fixed order by one
  function (tests from 0xAFB33B on). Before that 0xAEDBC0 counts those that are on, so that the last one draws into the final picture: an effect that is left out must not be counted either, so both tests are changed.
  `[Engine] PostEffects=0` skips most of the list (0xAFB3B2).

| Block, switch | Setting | Seen in the Epilogue (GOG, log and pictures) |
|---|---|---|
| ColorBalance +0x4c0, ColourControl +0x88 | | never on |
| AssassinFilter +0xa4 | `AssassinFilter` | never on, see below |
| BlurredMask +0xc4 | `Bloom` | always on |
| RadialBlur +0x1b4 | `RadialBlur` | on from the start of the King's first fight; smears the floor towards the edges |
| SelfOverlay +0x1e0, Glitcher +0x1fc, LumaRemap +0x360, Distortion +0x3e4 and +0x42c, GaussianBlur +0x534, MotionSmooth +0x474 | | never on |
| PrinceOfPersia +0x2b0 (edge detection) | `EdgeLines` | always on; thin bright lines on the scenery |
| DepthOfField +0x4fc | `DepthOfField` | on from the start of the King's first fight (distance 10.69, range 3, near 0, far 0.8: only the background); off in the opening |
| TextureOverlay +0x2e8 (not counted) | `Vignette` | always on; without it the corners are brighter (110 to 137 of 255) |
| second TextureOverlay +0x36c | | never on |
| Fade +0x294 | | on for some seconds during the opening |
| SSAO +0x540 | | never on, and its shader is missing in the PC's cache (family 0x4A) |

  "Never" is for two runs only: the opening and the King's first fight. Other scenes and the main game were not looked at.
* **Bloom and an effect before it:** an effect whose shader is missing draws nothing, and the next one then takes an old picture: glowing blobs and streaks (seen with AssassinFilter and SSAO switched on without a shader).
* **Outlines** are no post effect. A material with an OutlineExtend (cdb83afa) that is on (+0x48) is drawn a second time, larger and inside out (`OUTLINE` in ekgeneric.fx). Its virtual function +0x40 (0xAF8F60) registers that when a
  mesh is set up; with Outlines=0 ours does nothing. Seen: no more lines around arms, gloves and sword. Dark borders of the scarf and the clothes stay, they are probably in the textures (guess).
* **AssassinFilter:** the pass (0x4BCDB0) is complete and has values in the Epilogue's data (desaturation 0.8, opacity 1.29, tint 0.70 0.78 0.89), but its shader (family 0x29, ekassassinfilter.fx) is not in the PC's cache. We compile one of our own
  when the game asks for it (`AddShader` in `src/core/shadercache.cpp`), after the formula of that source; it keeps the alpha channel, where the source writes 1. Seen: much darker, more contrast. Works without the Epilogue's files
  too (switched on and compiled, start screen only).
* Seen on GOG, exit code 0 each time: the first five and Outlines off together, Outlines off alone, AssassinFilter on alone. Steam (2026-12-29, the Epilogue's opening, exit code 0): once with the defaults (log only), once with the first five and Outlines off and AssassinFilter on
  (log: all applied, the shader compiled; one picture, dark as expected). **Not tested:** the main game beyond the start screen.

## Field of view (2026-12-27, `fov.cpp`)
* **Where the angle comes from** (read in code, Steam addresses). Every Camera (3cb0eb33) has its vertical angle at +0x34 in radians, 0.768 (44 degrees) by default. The camera manager [0xF38298] has the
  active one in the handle at +0x4c (handle +0xc = object id). Once a frame 0x9F6050 takes its position, rotation and angle, lets the camera effects add theirs (0x9DF5E0, called only there) and
  writes them to every view (+0x80); 0x4252C0 makes the projection (+0x120) and the frustum planes (+0x200) from it. FOVScale multiplies the angle after the effects, at most up to 2.4 radians.
  No camera is changed, so game code that asks a camera for its angle gets the old one. So does the choice of the level of detail (0x91D820): it stays as fine as without the setting.
* **Culling** (0x91D820) makes its frustum from the view's projection, so it follows. Read from the running game with 200: view, projection and planes 88 degrees vertical, 119 horizontal (44 and 71
  before the start of the game's own camera).
* **Which cameras.** By class: free roaming, movement compensation (cracks), column, axis and spline cameras are scaled. Cutscenes (PathAnimationCamera), fights (LookAtTargetFreeRoamingCamera, Duel...,
  InsertCamera for the clash), PopFixedCamera, healing and the map keep their angle. In the data of the main game 11 scenes use a spline or free roaming camera; ten have cameras of their own and are
  left out by object id (the same on Steam and GOG), DE3_A1_SCE_CIN_WorldCorrupted shares its camera with normal play and is scaled. The Epilogue has no such scene.
* **Between two cameras** a transition is the active camera (+0x13c from, +0x140 to). 0x8E0400 mixes the angles by a curve; the scale follows the same curve. A cut changes it at once.
* **Seen on GOG**, windowed 16:9, exit code 0. Opening and King's first fight without the setting, with 130 and with 200: play is wider and nothing is missing at the edges, the cutscene keeps 14 to 26
  degrees, the fight 50.5 and its picture is the same. Epilogue save of area 5 with 150: walking and a rebound's spline camera 66 degrees instead of 44; after Elika's rescue (its shots keep their angle)
  the scale went from 1 to 1.5 within the transition without a jump. The close-up while the Prince drowns in the goo is a free roaming camera and is scaled too (16 to 23 degrees).
* Not tested: Steam (same patterns), the main game with its ten scenes, crack, column and axis cameras, levers and healing, less than 100, 21:9 together with it.
* `/fixedfov` (handler 0x404560) takes degrees and writes radians to the settings object +0x150. No code that reads it was found, so it was not tried.

## Draw distance (2026-12-30, `drawdistance.cpp`)
Three things appear or change while the Prince comes closer. DrawDistance multiplies the distances of all three. Addresses: Steam; read in code unless noted.
* **Objects.** The graphics settings [0xF30D34] have two distances beyond which an object is not drawn: +0x8 for entities with bit 6 of their flags (+0x68), +0x1c for bit 7, switched on by the byte +0xe0.
  Read from the running game: 70 and 150 m, on. 0x46B170 asks for them. +0xbc and +0xc0 (50 and 100 m) decide in the same way about casting shadows; they are not changed.
* **Grass.** GrassPattern (bdd96f63) has the distances at which it begins to fade and is gone (+0x2c, +0x30; 60 and 80 m from the constructor, the values in the data were not looked at). 0x4B88E0 copies them into
  the grass that is drawn. The main game has 91 patterns, the Epilogue two.
* **Models.** A LODSelector (51dc6b80) has up to five versions of a model. 0x41B790 picks one by (distance * scale of the object + settings +0x88) * settings +0x8c; no other reader of +0x8c was found. The
  main game's data has 1651, 1549 of them for goo: 804 have a simpler model from 20 m, the others only one model. About 100 objects of the areas OB and HC change at 20 to 65 m. The Epilogue has 258.
* **Seen on Steam**, main game, healed Temple and desert, 2560 x 1440, exit code 0: with 400 grass on the far dunes, stones and a beam of a ruin that are missing with 100; with 10 (test build) nearly no grass.
  Before the objects were added also 1000, and 400 in the Epilogue's area 5: no crash. As smooth as with 100 in a recording at 60 frames a second, as much address space free.
* **Not seen:** a model that changes (no goo or such object was in the picture). **Not tested:** GOG (the patterns match and the patched instructions are the same), the frame rate without a limit, slow computers.

* **Room for the draws** (2027-01-02, issue 24). The renderer has stores of a fixed size, made by 0x4D0420 and emptied for every picture: 8192 draw commands (renderer +0x800, capacity +0x804, used +0x808; 128
  bytes each) and 4096 packets (+0x8a0, +0x8a4, +0x8a8; 0xE0 bytes). When one is full, all further draws get the same spare entry and vanish or are drawn wrongly. Above 100 the loader makes both four times
  as large, about 6 MB more memory.
  Seen on Steam in the healed Construction Yard, camera tilted towards the balloons, 1920 x 1080: at 500 the commands were full at some angles, with a white patch in the sky and the ground without its
  grass; with the larger store only 8918 were used and the picture was right, in eight directions, also at 1000 (8970). At 100 up to 6971 were used. The packets reached 4019 of 4096, so their larger store has
  not been needed yet. The reporter's missing shadows are probably the same, but were not reproduced. GOG: same numbers in the code, not run.

Not covered by the setting:
* **Whole regions.** While the Prince is at the temple, the rocks with the gate across the desert are a simple stand-in; the real ones replace it when he comes past the end of the stairs. Seen in three recordings,
  always at the same place (43.55 s). The log has loads from PC_lod during these runs; which of them is this one was not looked up. More loaded regions would need address space.
* **Shadows.** They get finer as the Prince comes closer, the same with 100 and 400: see "Shadows". Multiplying +0xbc and +0xc0 by 4 as well (test build) changed nothing visible at the temple or in the desert,
  so it was left out.

## Shadows (2026-12-30, `shadows.cpp`)
Addresses: Steam; read in code unless noted. The same instructions and numbers are in the GOG exe (compared in the file).
* **How the game does it.** The sun's shadows are four square maps around the Prince, set up by 0x4A4250. Their radii come from the light's data (getters 0x910B50 to 0x910C70), without it 4, 16 and 64 m and the
  view's shadow distance (+0x88); the data's values are below. Each has 1024 x 1024 pixels, side by side in one R32F texture of 4096 x 1024. The pixel shader takes the smallest map that contains the
  point (`g_ShadowCascadeRangesMin/Max`), without blending: that is the border that moves over the temple's pillar.
* **Distances in the data** (2027-01-01, read from the files and in code, not tried in the game). The EnvArea (60c983d6) that the Prince is in replaces the light's radii if its switch is on: 0x6C2870 copies them
  from +0x44 to +0x50 into the light (+0x48, +0x78 to +0x80); 0x6C2700 and following blends two areas. All of the Epilogue's areas and the main game's `DE_EnvArea_Healed` have 8, 64, 128 and 500 m. The other main
  game areas have 4 and 16 m, then mostly 64 and 200 to 500 m; `OB_EnvArea_Healed` has 8, 32, 64 and 256 m. A pixel is 2 * radius / size wide, so with 1024 it is 12.5 cm from 8 m on in the Epilogue.
* **LuisText's shadow distances** (issue #2, `reparto.c`) are another thing than ShadowResolution: same pixels, other radii. Where the second is more than 5 times the first, 8, 64, 128 becomes 8, 24, 90. Calculated
  with 1024: 8 to 24 m 4.7 instead of 12.5 cm, 24 to 64 m 17.6 instead of 12.5, 64 to 90 m 17.6 instead of 25, 90 to 128 m 98 instead of 25. ShadowResolution=4096 alone has 3.1 cm up to 64 m. Not built.
* **ShadowResolution** makes the maps larger. The borders stay where they are. The size is in the code of 0xAF14F0 (texture, viewport), 0x4901B0 (whole-pixel steps), 0x4984E0 and 0x498AD0 (scissor), 0x4A4250 (bias:
  the diagonal of a pixel), and in the pixel shaders: 4096, 1024, 1/4096 and 1/1024 are constants in 2588 of the game's and 1969 of the Epilogue's, all that read the maps, and in no other (counted). They are replaced
  when a shader is created (0x4E4A00).
* **Pool of render targets** (0x4AA3B0). It gives out any free depth buffer that is large enough, and the colour target takes the size of that. The larger maps would fit the screen's passes, so the two kinds
  are kept apart. That it goes wrong without this is a guess, not tried.
* A card that does not allow a texture four maps wide gets the next smaller size (needs 16384 for 4096; not seen).
* **Seen on Steam**, 2560 x 1440, exit code 0. Main game, run from the desert to the healed Temple: with 1024 the blurred part moves up the pillar and the balcony's shadow is a smear until the Prince is near; with 4096
  the edges are sharp from the start and no border is noticed. 2048 seen on the way through the court only: between the two. Thin shadows (edges of stones, leaves) appear that are missing with 1024. The Epilogue's
  area 5 with 4096: normal picture, but the room is dark and shows no shadow of the sun, so its shadows are not checked.
* **Cost**, 1024 to 4096 (RTX 4070 Ti SUPER, same run): 500 MB more graphics memory, load 41 to 43 %, address space the same. 2048: about 100 MB, calculated.
* **Not tested:** GOG, slow computers and Steam Deck, a card with little memory, the frame rate without a limit.

## DXVK on Windows (2027-01-01)
DXVK 3.2.1, its 32-bit `d3d9.dll` next to the game's exe; ours in `Launcher` is another file and stays. No setting for it: the picture is the same and no gain was seen.
* **Seen on Steam's exe** (RTX 4070 Ti SUPER, ShadowResolution=4096, exit code 0 each time): a main game save in the desert and the Epilogue's opening, windowed at 1920 x 1080, each compared with a run without DXVK;
  the Epilogue's opening borderless at 2560 x 1440, with Alt+Tab away and back twice. Pictures alike except for the moment of the animations.
* **Graphics memory** of the whole computer rose by 1100 to 1130 MB with DXVK, 740 to 750 MB without (windowed runs).
* **Speed: open.** With DXVK mostly 164 fps, also with its own limit (240 for this game) and its vertical sync off; the cause was not found. In the Epilogue's opening about 280 at the end of the run, 245 without DXVK.
* **Not tested:** fights, full screen, Steam overlay, GOG, Ubisoft Connect, other cards, stutter while shaders compile.

## Fast menu (2026-12-26, `menuspeed.cpp`)
* Every page of the main menu has a film: opening, a part that repeats, ending. PreGameMenuHandler: films at +0xAC, "playing" flags at +0xF4, 18 of each. A press handler calls
  0x416710 (all films: leave the repeating part), and the page's state goes on only when its flag is 0. The film's event clears it (0x6C5770, kinds 3 to 6).
* Films take commands: 0 play (0x416440), 3 stop (0x4164E0), 5 stop and forget (0x4163F0: kind 5 also clears the film's pointer, read), 6 leave the repeating part (0x416710).
  The setting sends 3 instead of 6, as the start screen's state does itself when it has to leave early (0x6CC572).
* Measured on GOG, from the press to the next page: 1.5 to 2.0 s without the setting, 0.03 to 0.08 s with it.
* Level 1, before the flash fix, seen on Steam and GOG, exit code 0: Load page and a save of each game, quit to the menu, Bonus content and its pop-up, Options > Display, Extras, New game. GOG without the Epilogue's files: Options and
  back. Not tested: controller, the other pages of Options and Extras, the film that starts when nobody touches the menu.
* **Opening (2).** A film's movie (film +4) has the first and last frame of its repeating part (+0x20, +0x24); the player (0x4E8760) jumps between them with BinkGoto. Movie_Start (0x4A55D0)
  begins with BinkGoto(film, 1): it goes to the repeating part instead.
* Text and lines of a page are an animation of their own (menu +0x34 time in ms, +0x10 ms per frame, +0x3C playing), advanced by 0xC36AD0. A page takes no input while it plays, and it stops itself
  when it is open: frame 60 in the main menu, 45 in the other pages (30 on the loading screen). It is advanced frame by frame up to there in one tick. Bonus content has no stop (`bonus.cpp`): 45.
  The start screen: 210 (6.9 s, logged); its page +0x98 = 120 is not that frame. "Press any key" shows and is accepted once it has stopped.
* **No flash between pages.** Three causes, seen in 60 fps recordings on GOG: a tick without a playing film draws nothing, so the bare background showed for some frames; the closing page
  jumps to its closing animation (0xC36A40), whose first frame is almost white; "Back" makes that jump before it ends the film, a chosen line after it. Now the last picture of the old film is
  drawn again until the next one starts (0x4E7840; the player's update 0x4548F0 sets a flag that means "nothing drawn yet"), and the old page is held at the time where it was at rest.
  Letting the old film play on until the new one shows does not work: both are decoded into the same picture, which ends in blocks. Left over: the old page's text stands on the new
  background for 1 to 3 frames. With 1 the change still goes to white: the game's opening films begin with a white burst.
* Level 2 with the flash fix, seen on GOG only, exit code 0: "Press any key" at once and a press 1 s after the title opened, a save of each game, quit to the menu, Options > Display, Bonus content,
  Extras, Credits (they move on), New game. The other pages of Options and Extras: before the flash fix. Not tested: Steam, controller, the film that starts when nobody touches the menu.
* **Press and release.** The start screen acts when a button goes down, the main menu when it comes up: with pages this quick the Enter of the start screen also chose New game. The menu manager
  remembers the button that is down (+0x94, 0xAB8E40) and passes on only its release; a page that opens sets it to -1.
  The mouse has a way of its own (press 0xC3AD90, release 0xC3AF80) without such a check: one click on "Press any key" also chose the line of the main menu under the pointer. Now the release of a
  mouse button that was down when the page opened is left out. Seen on Steam with one click of 0.1 s on "Options", exit code 0: Options opened
  before, the main menu stays now, and a second click opens Options. A and Start of a real controller open nothing (the user). Not tested: GOG (the patterns match there).

## Button icons (2026-12-27, `buttons.cpp`)
The PC game shows an icon for the action (jump, sword ..) and then its keys, "[SPACE]", and with a controller connected "[SPACE / (A)]" (0x879670 writes the text). Only the last part is changed by
`ButtonIcons`; the action icons and the keys stay. `ButtonPrompts` changes the action icons.

* **Where "(A)" comes from** (read in code): 0x402C30 gives the name of a key; for a controller (device type 2) it is one character from the table 0xD29F6C, by button:
  4 Start U+2248, 5 Back 2260, 6 left stick 0111, 7 right stick 0110, 8 LB 2265, 9 RB 2264, 10 A 0101, 11 B 0102, 12 X 0103, 13 Y 0100, 14 LT 2265, 15 RT 2264, 16 to 19 the sticks again; 0 to 3
  (d-pad) nothing. **LB and RB have the pictures of LT and RT**, so a pack cannot tell them apart. That could only be changed with new characters.
* **Pictures**: glyphs of the fonts "Eng PC 32" (texture 67EDC007) and "Eng Input 28" (74B84007), both 128 x 1024 DXT3, stored upside down, icons 31 or 32 pixels wide at the left edge. The place is the same
  in all 12 tables of each font. Steam and GOG have the same bytes.
* **How**: 0x4CD580 hands a texture to the render thread. Before that, the icons are drawn into the two textures in memory. Glyphs have their size apart from the texture, so for icons above 32 pixels the texture is
  made 2 times as large, above 64 pixels 4 times (size, mips and format are stored twice: in the TextureMap and in its compiled object at +0x1C .. +0x2C). The letters are only enlarged, not sharper.
* **Packs**: `unsealed\buttons\NAME\` with `a b x y lt rt ls rs start back` `.png`. Empty borders are cut off, the shape is kept, a missing file leaves the game's picture.
  `PlayStation` comes from `dataps3.forge` of the PS3 version (`tools/buttons.py`), 64 x 64. The PC files have PS3 pictures too, but not all of them.
  `Xbox` (2026-12-31) is there for players who remapped their buttons and want to copy icons into their own pack. It comes from `Data360.forge` of the 360 main game (`Xbox_*_Map`, 64 x 64 DXT5):
  the PC files have the same pictures, compressed anew, but START and BACK only in the fonts. Both packs also have `lb` and `rb` (L1, R1), which the loader uses only for the action icons,
  and a picture of the controller for `ControllerView` (`controller_ps.png`, `controller.png`; 512 x 256 DXT3), which is not trimmed.
  Seen in the game (GOG, stand-in controller): a pack whose `a.png` is a copy of `Xbox\b.png` shows "[SPACE / (B)]".
  A PS3 texture's compiled object is 0x13237FE9, the length, 80 bytes of header, then the DXT5 blocks. Until 2026-12-30 the tool skipped 128 bytes, 3 blocks too many: all icons sat 12 pixels too far
  left. L2, R2, the sticks, START and SELECT were cut off there, and the missing strip showed up at the right edge, one block higher. Now all ten have an empty border on both sides. Seen in the game (GOG):
  cross, and SELECT put in the place of A, with the old picture (broken) and the new one (whole).

Seen in the game (GOG, King's first fight, window 960 x 540): "[SPACE / (cross)]", text otherwise unchanged, exit code 0. The controller was a stand-in `xinput1_3.dll` that reports an idle one.
Also seen with a pack of one 160 pixel icon and a broken file: icon right, the log names the broken one. **Not tested:** Steam with this version (an earlier one with fixed addresses worked), a real controller, the other nine
icons in the game, other languages.
Ideas for later: hide the keys, or the controller's part; change the controller's buttons. Groundwork: `controller.md`.

**Action icons (2027-01-01, `ButtonPrompts`, asked for in issue #5):**

* **In texts** they are the characters U+0116 Back, 0117 Start, 0118 LB, 0119 RB, 011A LT, 011B RT, 011E and 011F the sticks, 0122 Y, 0123 X, 012A B, 012B A. The 360's font ("Eng XBOX 32") has the buttons there, "Eng PC 32" the
  actions: so the PC only got other pictures. "Eng Input 28" has letters in these places and is left alone.
* **On pages** (prompts of the quick-time events, combo list, "Select" and "Back") they are the textures `PC_button_a_Map` and so on, see `controller.md`. 64 x 64 DXT1 with 7 mips, the picture a circle of 50 pixels; they become DXT3
  without mips, 2 or 4 times as large for larger icons.
* Without `ButtonIcons` the pictures come from the folder `Xbox`, not from the game's own `Xbox_button_*_Map`. The pictures are changed when they are loaded, so they do not follow the controller (`controller`; for `auto` see below).
* **Seen** (GOG): sprint hint "Tap (A) [SPACE / (A)]" and the prompt (B) in the King's first fight; main menu and Options with PlayStation icons; combo list with Xbox icons, and as before with `original`; the same with a pack of three 128 pixel icons: sharp, the missing ones stay as they are. Steam, by the user with PlayStation icons and a controller: main menu, combo list and its tree view, hints without keys, R2 as the deflect prompt. **Not tested:** Ubisoft Connect,
  other languages.
* **Keys in the texts:** "(A) [SPACE / (A)]" says the same twice, so while the game sees a controller (0x528F00) the text stays without the part in brackets (hook of 0x879670). Without a controller it is "(A) [SPACE]". If the pack lacks
  a button that the text needs, the brackets stay. Seen on GOG: "Tap (A) Repeatedly" with the stand-in controller, "Tap (A) [Space] Repeatedly" without one. A hint on the screen is not written again when a controller is connected (seen), the next one
  is right.

**Following the device used last (2027-01-02, `ButtonPrompts=auto`, `lastdevice.cpp` and `buttons.cpp`):** our own addition.

* **Which device:** the game measures for each device how long it has been idle (method 9 of its group: 0 while a button is down, the mouse moves or a stick or trigger is out of the game's dead zone). The shortest time wins; while both are in
  use nothing changes. No controller, or the last one unplugged: keyboard. At the start: the controller if one is connected.
* **Pictures:** what draws a texture reads the number of its Direct3D texture from a small object of the TextureMap each time (+0x58, its +8; read in code at all places found). So "Eng PC 32" and the twelve `PC_*` textures are handed to the render thread
  twice, as in the game and with the buttons, and a switch exchanges the two numbers. Nothing is uploaded while playing.
* **Texts:** the hint's object has a method that runs every frame (0x7BBDD0), +0x54 is not 0 while a hint is shown, and its two text elements are at +0x84 and +0x88. The texts are kept as they were before 0x879670 added the keys, and written again with
  0x6B3B30 when the device changes. 0x879670 asks for a controller at +0x48; that answer is no after keyboard or mouse, so the brackets name only the key. Its third caller (0x6E7909) writes random tips that change by themselves: the next one is right.
* **Seen** (GOG, stand-in controller, keys and mouse from the test input, exit code 0): sprint hint in the King's first fight, rewritten several times while it is on the screen, "Tap (cross) Repeatedly" <-> "Tap (jump) [SPACE] Repeatedly"; the same after
  the controller is unplugged; "Select" and "Back" in the main menu, Options, and pause menu, and the pop-up of Bonus content, after a key, a mouse click, and the controller. The textures are loaded once, also when going from the main menu into the Epilogue and back to the main game.
  `controller` and `original` as before (seen when they were still called 1 and 0). **Not tested:** a second visit to the Epilogue in one run, Steam, Ubisoft Connect, a real controller, Steam Input, prompts of fights and the combo list with `auto`, full screen with Alt+Tab.

## Ghosts from the Past (2026-12-27, `gametitle.cpp`)
`[Extras] GhostsFromThePast` (off by default), our own addition: shows an unused picture of the game on the title screen.

* `GameTitle_Map` (A03CC167, 512 x 64, DXT5) in Game Bootstrap reads "Ghosts from the Past", black with a pale glow. The Xbox 360 main game has a texture of the same name and id. Its MapSpec is listed in all
  12 layouts of `MagmaPregame_MGB`, but no element refers to it, there or in the 360 file, and the PC exe has neither its name nor its crc (pictures that code sets, as `PreviewCanyon`, have their
  name there). The 360 code was not searched. That it was a working title is a guess.
* The title page is the film `StartScreenE3.bik` (it has the "Prince of Persia" logo; no texture of that logo was found), a gradient and "Press START button", handler `StartMenuE3Handler_m`.
* We add an image element to the page (crc 15653C5B) after the layout is loaded, with the keys of the button: visible from frame 195 to 210 on, gone at 225. The format is described in `gametitle.cpp`.
  The Serialize function has no pattern of its own (a sister class has the same code), so its place in the class's table is replaced (`MagmaMgbFile_Vtbl`).
* Its y is that of the 720 lines of the picture. The button's 675 is on a page of 960 lines, although both are on the same page: measured, reason not known.

Seen on Steam in a window, 960 x 540 and 1280 x 800: between logo and "Press any key", goes away with it, exit code 0. **Not tested:** GOG, other languages, 21:9.

## One hit kill (2026-12-31, `onehitkill.cpp`)
`[Trainer] OneHitKill` (off by default), our own addition, in the main game too and without the Epilogue's files.

* Damage to the enemy of a fight goes through 0x7F8CC0 (goal, damage, flags; seven callers, all in the goal's code). Flag 2 = a hit, 1 = multiplied in the weak state. It calls the health object's slot 8, which
  takes the damage off and at 0 calls slot 9, the enemy's death. We raise the damage of a hit to the health that is left; everything after that is the game's.
* **Immune enemies:** the game asks for that (0x7DF010) before it gets here, so no hit reaches this function. Two of them get their own treatment where the enemy's hit reaction starts (0x802EB0, sends event 0x2b):
  * *The Warrior* of the shape-shift arenas: the change to the Hunter is asked for, as after a won ledge struggle. The Hunter turns back by the game's rules (time and distance, or Elika saved the Prince); another hit changes him again.
  * *The King in the Ballroom:* both fighters are moved before the reaction starts, he with his back to the ledge (arenas 1 and 2) or to the wall at the throne (arena 3), the Prince 1.8 m in front. Then 0x8222B0 looks behind him again
    (fighter's actor +0x140: squared distance, point, normal, +0x30 type: 1 wall, 2 ledge) and the reaction itself decides that he is thrown (0x7D7D00, fighter +0x458). The game counts 2 m as near enough at least: at 2.5 m and 3.8 m he was not thrown.
    Places: arena components c31249c1, c31249e1, c31249d3. His health is never touched there, a kill would skip what ends the arena. Any hit reaction counts, also the one from Elika's attack.
  * *Elika is down* (only arenas 2 and 3 need her): the Prince's strength would be 0 and he would lose the struggle at once. With the cheat the struggle is prepared again without her, with the actions of arena 1 (`struggle.cpp`, `g_alone`).
* **Protected enemies:** behaviour +0x90 (slot 0x148), set by scripts: slot 8 does nothing then. The guard of the main game's fight tutorial has it until the last hint is done. His hits are left alone.
* Kills without health (thrown into an abyss) do not come through here and are unchanged.

Seen on GOG in a window, exit code 0. *Main game's tutorial, real clicks:* 2, 2 and 4 damage while the hints are shown, nothing lost; then 6 raised to 25 of 25, the arena ends and the cutscene 11180000 starts.
*Epilogue, a hit of 10 sent by a test build through the game's damage handler:* the Hunter (area 8) 135 to 0, the arena ends and play goes on (without the setting 135 to 125); the King's first fight 5000 to 0, the same;
the Warrior and the King in the Ballroom's first arena lose nothing. *Without the Epilogue's files:* only that it is switched on.
*Ballroom, scripted keys (sword, E, tapping), 2026-12-31:* one hit each in arenas 1, 2 and 3 led to the struggle, the Prince won all three and the scenes c593cc74 and c4b5cf8b followed; the same with Elika made unavailable by a test build.
*Warrior, area 8, scripted keys:* each of five landed hits (sword or Elika) started the change; the Hunter that came was then killed by a real sword blow (2 raised to 135) and the arena ended.
**Not tested:** Steam (the patterns match there), the main game's bosses, whose fights have scenes at certain health levels that are now jumped over, the Warrior in areas 3, 5 and 10.

## No damage (2026-12-31, `fightcheats.cpp`)
`[Trainer] NoDamage` (off by default), our own addition, in the main game too and without the Epilogue's files.

* The Prince has no health points. His health object (vtable 0xD6CC60) only knows "wounded" (his interface, slot 0x188 sets it, 0x18c asks): the first hit wounds him, a hit while he is wounded calls slot 9 (0x7DF510), which starts Elika's rescue (interaction 1).
  The enemy gets his health back after a rescue.
* We leave out slot 8 (0x7CE4C0, a hit) and slot 7 with 1 (0x7CE410, wound him; a lost struggle). Both belong to the Prince's class only. The game still plays the hurt reactions.
* **Damage types** (event +0x18, handler 0x74C350, 0x73EE60): 2, 3, 9 and 10 call the rescue directly. 10 is deadly ground (0x7E9850), without the rescue he would stay down there, so these are left alone. 9 ends an enemy's
  complex attack; seen only while the Prince was wounded, otherwise the same attack ended with type 4, which knocks him down. So it does not come up with the cheat. That the game chooses by "wounded" is a guess from these runs. Types 2 and 3 were not seen.

Seen on GOG in a window with an idle Prince, exit code 0. *Without the cheat (area 8, Warrior):* wounded by the first blow, a rescue after 30 s. *With it:* Warrior (area 8), Hunter (area 8) and the King pushing the Prince to the ledge six times
(Ballroom, arena 1), 40 to 60 s of fighting each: never wounded, no rescue. *Main game:* the guard of the fight tutorial hits him five times, the same.
**Not tested:** Steam (the patterns match there), the main game's bosses, enemies' attacks on Elika.

## Elika never goes down (2026-12-31, `fightcheats.cpp`)
`[Trainer] ElikaNeverDown` (off by default), our own addition, in the main game too and without the Epilogue's files.

* **How she goes down** (read in the code): an enemy who catches her attack holds her and ends it with event 0x1e to her. Int 1 = he throws her down, 0 = he only lets go. Her handler (0x77EFE0) then sets +0x124 = 1, and her update (0x75D500)
  turns that into the knocked-down state: time from settings +0x4c, +0x50 until the Prince can help her up.
* We let the handler run and take the request back, so the grab and the throw still play and the enemy's attacks stay as they are. Leaving out the grab itself would have changed which attacks an enemy uses.
* Event 0x30 makes the same request at the start of a fight. In our logs only the King's first fight (6529c01e) has it: the scene before it leaves her on the ground. We leave that alone.

Seen on GOG in a window, area 8, Warrior, Elika's attack pressed all the time, exit code 0. *Without the cheat:* thrown once, state 22, and she took no further part until the run ended 36 s later. *With it:* thrown three times, about 2 s
after the enemy let go she was back and attacked again; a wall struggle right after a throw worked with her. All three stages of the King and the main game's fight tutorial were played with it on, but nobody threw her down there.
**Not tested:** a throw by the King, the Hunter or a main-game enemy; Steam (the pattern matches there).

## Noclip (2026-12-31, `noclip.cpp`)
`[Trainer] NoclipKey` (empty = off by default; an unknown key is off too, with a line in the log), our own addition, in the main game too and without the Epilogue's files.

* **Moving:** every frame of the game's clock his place is set as the test teleport does it: body (0x799FF0 stores the target and a flag, the body's update 0x86F970 puts the body there) and entity, with speed 0. The pause menu holds him too.
  Speeds are ours: 10 m/s, three times that when fast.
* **Direction:** active camera [0xF38298]+0x4c, +0x20 its rotation as a quaternion; local y is forward, x right.
* **Controls:** `Input_Axis` (0x528760, device, action) gives the value of an action, for keyboard and controller: 16 and 17 = left stick or WASD (1 = right, forward). Buttons are asked with `Input_Held`, the mouse has no value there.
  Up = 0 (Space, A), down = 12 or 13 (right mouse button, RT, RB), faster = Shift, 10 or 11 (T, LT, LB). All actions and their buttons: `controller.md`.
* **It waits** where the game moves him: duel manager +0x34 = 0 (a fight), active camera a PathAnimationCamera (cutscene, also the rescue's shots), movement mode 0xf (Elika saves him). Then it goes on from where he is.
  The first version did not wait: it held him in place against the scene and in the fight. If something else moves him more than 3 m, his new place counts.
* In the air he stands, for the game too (mode 4, see the two bugs below). The bottom of an abyss does not save him while he flies (until 2027-01-01 it did: canyon, z = -39). Let go high up, he falls and is saved as usual.
* **For a menu in the game:** `NoclipSet` and `NoclipOn` are apart from the key. `trainer.cpp` has a tick of its own on the game thread. The other cheats still put in their hooks only at the start and cannot be switched while playing.

Seen on GOG in a window, exit code 0. *Main game, canyon:* flying in all directions, fast, pause menu, landing; the scene 1023081d and the fight after it with noclip left on; a rescue, after which it went on. *Without the Epilogue's files:* flying and the rescue. *Epilogue, area 10:* out of a building through wall and rock to beyond the edge of the level.
On Steam only flying in the canyon was seen.
**Two bugs reported by a player, fixed 2027-01-01** (addresses: Steam). Both were reproduced with the old build in the Water Tank first.
* *He held on to ledges, beams, and bars, and noclip dragged him along in that state.* What the Prince does is a state machine (`ContextID`, the movement mode of `Actor_MoveMode`: 4 ground, 8 air, 9 ledge, 0xa wall, 0xb sliding, 0xd beam,
  0xf rescue, 0x10 fight, 0x21 column, 0x22 crank), and noclip only moved his place. It now has the state machine stand still while it moves him: the byte +0xa8 of a layer (six of 0xb8 bytes from +0x44 of the controller, 1 = movement) means "changed since the
  last update", and the next update (0x9DC8E0) skips the layer and clears it. If he is in any other mode than 4, the game's own reset (0x72EC90, as when he appears) ends it first, and he lets go. He therefore flies in the pose of standing, not of falling.
* *Elika saved him in shafts although he did not fall.* It is not the depth: a trigger sends a `SaveMeEvent` (0x69CF70; +0x50 = 1 rescue now, +0x54 = 4 `SaveMeType_Tremor`), past the update of the state machine. The states for sliding do not accept it, so he could slide
  down the same shaft. Noclip leaves that event out while it moves him.

Seen on GOG, Epilogue, exit code 0: one scripted flight through the Water Tank with the old and the new build (old: caught by a beam, mode 13 even 20 m away from it, and saved at z = -6.7; new: neither); noclip switched on in a fall and while hanging on a ledge, then walking and
jumping as usual; a cutscene and the fight after it starting while he flies. Switched off inside that trigger, he falls and is saved as usual. *Main game, canyon:* down to z = -113, switched off there, saved.
*Not tested:* switching it on while he is on a beam or a bar (only being caught by one while flying), Steam with this change, and scenes and fights of the main game with it. The replay (`routeplay.cpp`) moves him without this, because it needs the state machine.

**Not tested:** flying with a controller (that its buttons give these actions was seen), goo and traps on the way, areas that are not loaded yet, what flying past triggers does to the story. After a real fight has ended it should go on as after a scene; only the start of a fight was seen.

## Free camera (2026-12-31, `freecam.cpp`)
`[Trainer] FreeCamKey` (empty = off by default), our own addition, in the main game too and without the Epilogue's files.

* **Picture:** 0x9F6050 takes position, rotation, and angle of the active camera once a frame, calls `Camera_ToView` (0x9DF5E0, camera effects), and gives the result to all views. We redirect that one call (0x9F617B) and put our place in
  behind it. The game's cameras are not touched, so its own picture is back at once. `FOVScale` hooks the function itself, both work together.
* **Input:** 0x5334F0 (called at 0x846229) writes the state of every player once a frame. Input manager [0xF0E804]+4: +0x24 players, +0x28 their number. Player: +0x10 and +0x20 the 16 buttons of the last and of this frame, +0x150 the values
  of the actions, +0x190 the same as vectors, +0x5a8 the mouse, which the game's camera reads from there (0x528B20). We read it for ourselves, then clear all of it but action 9 (pause).
* **Pause:** [0xF0E860] is the list of pauses, +0xc their number: 0 while playing, 2 in the pause menu. While there is one, nothing is cleared and the camera stands still. The game's clock (0xF33318) is no sign for it, it **runs on** in the pause
  menu (measured, main game, `FastTransitions=2`). With the clock as the sign the menu got no keys and could not be left.
* **Turning** as measured with the game's camera: 1 radian per unit of the mouse to the side, 2 up and down, 3.7 radians per second with the stick. The game's options to invert the camera (+0xe2, +0xe3 of [0xF30D34]) count (read, not tried).
  Stick and mouse arrive in the same action (20, 21), so the stick is asked with XInput once more. Flying speeds are those of noclip.
* The world goes on: enemies, scenes, falls. Nothing is frozen. The camera also stays in place during a cutscene. That areas load around the Prince and not around the camera is a guess.
* With noclip on as well, the camera gets the keys and the Prince stays in the air.
* It needs a Prince: it cannot be switched on in the main menu and goes off when a game is left.
* **For a menu in the game:** `FreeCamSet` and `FreeCamOn`.

Seen on GOG in a window, exit code 0. *Main game, canyon:* flying with the keys, turning with the mouse and with a stand-in controller's right stick, both at the game's speed; the game's camera is where it was afterwards, the Prince did not
walk with W held; pause menu opened, used, and left with the camera on; the key does nothing in the main menu, and after "Quit to main menu" the camera is off. *Epilogue, area 10:* out of the building through the wall, with noclip on and
`FOVScale=130`; afterwards the same picture as before.
*Steam, main game, canyon:* switched on and off, flying with the keys, exit code 0; the same for noclip.
**Not tested:** a real controller, fights and cutscenes with the camera on, the options to invert the camera, areas far from the Prince, the game without the Epilogue's files.

## Hidden settings
They work in any `unsealed.ini`, but are left out of the template and the README on purpose. Add the section and the key by hand, or pass `--ini "Section.Key=1"` to `pctest.py`.

| Setting | When missing | Effect |
|---|---|---|
| `[Menu] EpilogueSaves` | 0 | for development (`bonus.cpp`, g_shortcut): opens the Epilogue's list of saves at once, at the start and after "Quit to main menu" in the Epilogue. It presses the start screen and Load game with the Epilogue selected. "Back" leads to the Bonus content page, "Back" there to the main menu. Makes tests much shorter: Enter at 13 s and 19 s loads the newest save. Was in the template until 2026-12-26, so an older `unsealed.ini` can still have it on |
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
* So nothing is cut: TimeMgr +0x1c (base speed, 1) is raised for the frame's clock update, up to 60 times, at most 0.5 s of game time a frame (30 times at 60 fps, 60 from 120 fps on). Only
  while a PlayerActor has a running ActingClip (the scene moves the Prince), or another actor has one that was started together with a CameraClip
  (a shot without him, 2026-12-26), i.e. not in the fight, and not while a PopCreditsClip runs. A gap of up
  to 0.3 s is a change of checkpoint.
* The limit was 30 times until 2026-12-31. GOG, no frame limit: opening of the Epilogue 4.2 -> 2.0 s, end of the last fight (c4b5cf8b) 0.9 -> 0.6 s; the same clips end as before (in the opening and the King's
  first intro also as without a skip, 49 clips; `UNSEALED_TEST_CLIPS=1`), exit code 0. 1 s a frame was tried at 60 and 30 fps: also the same clips, but an animation ends about one step early and the
  rest of its part of the scene then runs at normal speed, so the end of the last fight took 1.6 s instead of 1.1 s. The Ballroom fight won with OneHitKill (GOG) and c4b5cf8b skipped at 60 times in 0.7 s: the throne is covered in goo afterwards as it
  should be. Started by hand (`UNSEALED_TEST_SCENE`) without the fight, the same scene leaves it empty. Not tested at 60 times: Steam, the main game.
* **The Prince fell through the floor after a skip** (found 2027-01-01; the skip worked the same way in v1.0.0-rc1 to rc4): in the frame in which the scene let go of him he fell for the whole step of up to 0.5 s
  at once. The King's second fight (c8cf4004, arena c31249d0) starts 0.24 m above the floor: 2.5 and 2.0 m down in one frame, then on to 10 m below, and the King charged past him and off the map. Seen frame by
  frame in two runs at about 60 fps; other runs went well, presumably depending on where the last step ends. Now that frame's time is set back to what it is without the skip (0x4E9F20, seconds of the frame) as
  soon as the scene no longer moves him. GOG, Epilogue from the PS3's files: he stays at his height in three runs out of three, and the fight is won in a fourth. Not tested: Steam, the main game.
* Sounds play in real time. Speech (sounds with a subtitle) and sounds a clip waits for (SoundPlayClip without +0xc6) are stopped (0x8F20A0).
* Subtitles have their own queue in real time (page 71665929 +0xb4, ring at +0x50). What the game does when it cuts speech off (0x7C5770) only
  shortens the waiting lines to the time for reading; they still come one after another. The entries are set to 2 = done, the widget's update
  (0x7C35F0) then removes them and hides the box.
  A line that began during the skip still showed for a moment, with the text of the line before it (seen in a recording, 2026-12-30). Now the widget's switch for subtitles (+0x68) is
  off during its updates while it is fast; the game then empties the queue and the text itself. Seen on Steam in the first cutscene: gone at once, nothing flickers. Not run on GOG.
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
