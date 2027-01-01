# The "Bonus content" menu and switching between the games

The game now starts normally with the mod installed; main menu -> Bonus content -> Epilogue -> New game / Load game. New game or Load game in the main
menu selects the base game again. `install_pc.py install` no longer writes `scimitar.ini`; `--boot` does (direct boot into the Epilogue, tests only).
Code: `src/ui/bonus.cpp` (menu, page, pop-up, save list), `SelectGame` / `SwitchDone` in `src/dlc/dlcworld.cpp` (the switch).

What a switch needs (each missing step gave a wrong start that looked plausible, compare with a fresh start of the game, not only "it runs"):
1. The world: selecting the Epilogue unloads the base world. Load it again with the settings block recorded at startup (`LoadWorlds`; an empty block loads nothing).
2. The mission: `pop0_root` 6b866308 is not part of the world; `RequestLoad(0, -1, id, null handle, 0, 0, 0)`, then SetMission (as 0x406EE0 does).
   Without it a loaded base save showed another place, and New game showed Prince and Elika standing on a pale plain without the opening.
3. A world reset, 0x8462E0 (sets bit 0x10 of [0xF38694]+0xE0, the frame tick clears it when done, 6 frames), before New / Load.
   The engine does this when a game is quit, but then the other game is still selected. Without it New game stays black.

Saves: both games share the folder. The area code at 0x2043 (`<hash>.X05`, autosave `AUTOSAV.X05`) tells them apart, X00..X0B = Epilogue. The list only gets
the saves of the selected game. Replacing a save deletes a list entry by index (0x8E3800, before the write 0x8EF270); hooks refuse to delete a save of the other game.

Tested automatically: GOG and Steam: Epilogue load -> quit -> base New game (opening plays). GOG: Epilogue -> base Load, base Load -> Epilogue New game,
Epilogue twice in a session, save to a new slot, overwrite a save. Steam: mouse through page and pop-up, Extras, normal exit, `--boot` start.
Not tested: a real autosave after a switch, gamepad in the new page and pop-up, other languages, long play after a switch.

Test: `tools/scenarios/switch_games.sh` (Epilogue, quit, main game's Load page, Epilogue again); its times and clicks are the recipe. In the pop-up Enter and Space take the line with the focus, New game at
first; arrow keys and R do nothing. For Load game click its line (`0.458,0.644`), about 10 s after Enter on the page. The log tells what was chosen: "pop-up answered 1" is New game, 2 Load game.

## Page, loading screen, input

- Page film: the Bonus content page uses the Load page's film (pregame+0xCC, playing flag +0x114) as on the Xbox. The Load page must not queue the same
  film right after it ended: its background stays black then. The playing flag is cleared first, and the movie's end mark (film +4, +0x2A) is set a picture of the film later, about 30 ms (logged on GOG).
  Until 2027-01-01 the mod waited 30 frames, which at the 1,700 fps of a full-screen menu without a limit are 18 ms (black page seen on Steam by the user). Now it waits for the mark, half a second at most. Seen by the user on Steam, full screen: the background is there, no black between the pages.
- No loading screen of our own any more: the switch (about 20 ms and 6 frames) runs while the pop-up closes. New game shows "Loading / Epilogue"
  (key baef29d8 7985954b "Into The Storm" is answered with the word for Epilogue while the Epilogue is selected).
- Pop-up: see "Pop-up as on the Xbox" below.
- Menu input: 0xAB8E40 asks each device for pressed / released buttons 0..3 = A, X, Y, B (codes 0x200, 0x202, 0x203, 0x201). The pop-up acts on the release,
  and only of the button remembered in MenuMgr+0x94.
- Tested: GOG New (Space), Load (R, a key of the first pop-up; it no longer works), cancel (Esc) and reopen, Back; Steam Load, quit, base New game ("Into The Storm", opening plays), Extras, click on Load.

## Back on the Load page (2027-01-01)

- The front end is a state machine: each page is a state, its update posts an event, and a table says which state follows. There is no history of pages: "Back" is a fixed event of each page. 7 is the main menu,
  8 Load game, 3 Options, 10 Extras (read, PC and 360).
- The Load page's Back posts 7 on PC (0x6CC98E in 0x6CC910) and on the 360's disc. The TU (0x8264C548) posts 0x14, the Bonus content page, if a DLC is selected (game manager +0x378). Ported in `LoadPagePost`
  (`bonus.cpp`): with the Epilogue selected Back goes through the main menu's state, without its page, to Bonus content. With the main game selected it is the main menu as before.
- Both pages play the same film, so Back needs the same wait for its end as Load game in the pop-up (`FilmForgotten`, see "Page film" above).
- Seen on GOG in a window: Back from the Epilogue's saves, twice in a row with Load game in the pop-up in between, without a limit of the frame rate; Back from the main game's Load page. `switch_games.sh` with `[Menu] FastTransitions=2` ran to its end. Not tested: Steam, controller.
- **Picture flash, fixed in both games** (`ShowPicture`, always on). The save's picture flashed for one frame in the white burst while the Load page opened, and faded in half a second later. The game's own fault: seen with a
  main game save in a build without this change. A menu's animation leaves out hidden elements (0xC391A0), and the game shows the picture after that frame's step (0x6F07B0), some frames after opening, when the save list
  is filled: drawn once without its fade-in. Now the picture gets the step when it is shown. Recorded on GOG, about 30 pictures a second: no flash with a save of each game, and with `FastTransitions=2` (main game).
  Not tested: Steam, several saves in the list.

## Pop-up as on the Xbox (2026-12-22)

The user's Xbox screenshots and the title update (0x826BBD88, condition 0x82647B60) agree on three versions, now also on PC:

| | text | lines |
|---|---|---|
| Epilogue save exists | "Select between ..." | A New game, X Load game |
| no save, main game completed | "Select between ..." | A New game, B Cancel |
| no save, main game not completed | spoiler warning (LocStringId 4) | A New game, B Cancel |

- Input is the PC game's own: Space / Enter take the line with the focus (New game at first, afterwards the line used last), a click takes that line,
  Esc takes the *second* line, whatever it is; no arrow keys. Only additions: B / Esc answers Cancel when the second line is Load game, pad X answers Load game.
- Icon: second button's icon content +0x18 = MapSpec; set to PC_button_x_MapSpec (blue sword) while our pop-up is used, put back in the main menu state.
- "Completed": 0x6C9BF0 reads the loaded world's copy (+0x33, there is a world behind the menu), the profile has it at [0xF37F64]+0x37E. Either counts.
- Load page picture: 0x6E6D30 (area code "<hash>.X05" -> MapSpec) knows no Epilogue areas; they get PreviewGeneric_MapSpec as in the title update.
- Tested, GOG: Esc and reopen, click Load -> picture -> save loaded, quit pop-up has its red icon, spoiler warning, click New -> "Loading / Epilogue" -> intro.
  Steam: all three versions (completed flag set in memory), Space with the focus on New / on Cancel, click Cancel, Esc, click Load -> picture.
- Not tested: gamepad (X = Load, B = cancel), a real completed profile.

## Languages (2026-12-30)

- The main menu asks for "Bonus content" before any LocalizationPackage is loaded, so the text was English in every language. Until then the language now comes from the exe's own
  setting (`TextLanguage_Get`, 0x51F210). `ListItem_SetText` (0x79D560) needs the children 1 and 2 of a main menu row; the page's row has its text in child 5, so setting it by key
  did nothing and it always said "Epilogue". It now gets the word when it is added. The words are the names in the 360 package's header (en, ja, de, fr, es, it, ko); Dutch: `differences.md`.
- Seen on Steam (windowed): main menu and page in French, Spanish, German, Italian and Dutch; in Dutch also the pop-up, the spoiler warning, the opening's subtitles and a loaded save.
  Not tested: GOG (the pattern matches in its exe).
- Dutch (13) has all 871 texts of the Epilogue and English voices, as in the main game.
- The exe knows seven more languages (Polish, Chinese, Hungarian, Japanese, Czech, Korean, Russian), but the PC game cannot show them (read in the data, not run): "Main menu" was not
  found in any of them among the menu texts, and the subtitle font lacks their letters. The Epilogue has Japanese and Korean texts; its Czech package is only "Empty_String".

## Menu music and early start after a switch
User report: menu music gone, then on New game a scream and a flash of the Prince falling, and the intro without Elika.
Both came from the world reset that `SelectGame` requests while the menu is open (Load game, Back, New game shows it):
* **Early start.** The reset lost the menu's pause, so the next New game ran behind the loading screen. `SwitchDone` now ends the
  pause at the request, as the engine does when the player quits (0x6D9BCD), and pauses the new world after 3 frames (0x6DF4C0).
* **Music.** The menu music (event 0x46EADC) is a rule in the front end's own object pack, played while the menu state (game
  manager +0x130) is 0xD..0x1A. The reset frees the pack. `LoadFrontEndObjects` asks for it again (0x9BA100 on [0xF0E868], flag
  0xF45147), as the engine does at start-up and on quit (0x6D9C4B); entering a game unloads it (0x9BFA40).
* Checked with an audio meter and pictures. GOG: Load/Back/New, New directly, load a save and quit, back to the base game with
  New game and with Load game/Back. Steam: Load/Back/New, base New game. The music is back about 5 s after the switch.
* Pad X and B in the pop-up: confirmed by the user.

Start-up crash in the user's log (10:38, once, 0x416415): base game bug, not fixed. 0x90E9D0 skips the start-up film when a
controller button is pressed and used a film object (+0x4C) whose memory was already reused. The crash logger faulted while
reporting it and wrote dumps of itself; `Veh` in diag.cpp now ignores its own faults.

## The Xbox 360's saving notice (2026-12-28, `src/extras/savenotice.cpp`)

Seen once by the user on Steam: "When the game is saving content, an icon will appear ... Xbox 360 console ..." lay over the main menu, the menu worked behind it, no button closed it. It went away when a
game was loaded and was back after quitting to the menu; not seen again after a restart.

* What it is (read in the game's data and in the running game): the page `P_MainMenu` (MagmaPregame_MGB) contains the page 1289d6a7 of MagmaCommon_MGB as its layer 588eac9a, a clip with its own timeline:
  layer +0xC = component, that one's +0x34 = clip, +0x64 = time in ms, +0x6C = playing. It is created playing, and the stop at its frame 0 holds it, invisible, in the first tick of the page.
  Once it plays from there it stops at frame 15, visible. Neither number is in the exe, so no code there was found that closes it.
* Started by hand in memory it gives the same picture as the user's screenshot.
* **What starts it is not known.** Not the cause, tried on the first opening of the main menu: a freeze of the game (1 s or more) at the page's frames 0, 50, 58 and 59, and many frames of 0.067 s in a row.
  Steam's log has the controller's Home button at 11:51:03 and 11:51:07 in that session, some seconds after a quit to the menu: a possible cause, not checked. Not tried without the mod.
* Fix, always on: before each update of the menus the clip goes back to frame 0 if it has left it. The log then has "saving notice had started" with the state of the menu: look there if it happens again.
* Tested on Steam in a window: a normal opening logs nothing; clip started, and set to the state of the screenshot: closed in less than 0.1 s, exit code 0. Not tested: GOG, after loading and quitting, a controller.

## Planned: "Load game" in the pause menu (nothing built yet)

What is known already (Steam addresses; "read" = only read in code):
* **World reset, 0x892FB0** (TU 821FB0C0), all in one call, read: every world is taken down (0x923AA0, component slot +0x38), all graphs are reset (0x960340), the world's objects are reset (0x910860),
  **a pending save is applied (0x8B3780: only if save manager [0xF0E85C]+0x178 is set, from +8 / +0xC)**, the worlds are brought up again (0x923BA0), +0x178 is cleared (0x8A3CE0). So a load is: state in the save manager,
  flag +0x178, then the reset. Who fills these for a chosen file was not looked at.
* Request a reset: 0x8462E0 (`World_RequestReset`), done in the frame tick at 0x896EAB. Ending the menu's pause first: `SwitchDone` in `dlcworld.cpp`; a reset under the pause loses the pause.
* The Epilogue's rule books survive a reset and are back in the same frame (`graphs.cpp`). Seen in the log: load, quit to the menu, load again. Loading straight from a running game was never tried.
* Save list, filter by game, pictures: `bonus.cpp`. Only saves of the running game may be offered: loading one of the other game needs the whole switch at the top of this note.

* The pause menu's page (read, 2026-12-26): MainPauseMenuHandler_m (fe00a964), model vtable 0xD544D8. Bind 0x6A5780 (slot 0x60) fills the list (model +0x58) with Resume, Save, Options, Quit, by the
  same calls as the main menu; press handler 0x6989C0 (slot 0x3C) reads the row at 0x698AAF (jump table 0x698B80). 0x6A0930 switches Save Game on and off by its row number, so a new line belongs below it.
* Simplest way (idea): our line quits as "Quit to main menu" does, then the main menu opens its Load page by itself, as `[Menu] EpilogueSaves` already does (`g_shortcut`).

Still to find out: whether the main menu's Load page (it belongs to the pregame handler) can be opened from there, or whether loading must go through quitting to the
menu; the loading screen; what our own state (fight, shape-shift, traps, cutscene skip) does when the reset comes in the middle of play.

## Where the texts come from

The title update has them in all its languages as UTF-16BE strings (`out/x360/tu.pe`: "Bonus content" 0x82030558, "Select between ..." 0x82030440 + 0x820304A8);
`tools/gen_dlc_strings.py` extracts them. The PC exe has a dormant `DownloadableContentMenuHandler_m` (0xD5C050); the 360 disc has it too, the TU a changed copy (0x8204D37C).
