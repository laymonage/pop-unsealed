# Handoff: cutscene skip in the main game (written 2026-12-25)

**Start here** to test or fix the cutscene skip in the main game (POP0WORLD). In the Epilogue it is done, merged and tested by the user on Steam
(keyboard, controller, fight intro and outro, credits, quit to menu during a skip).

## State
* The skip is on in the main game too (`repop.ini [Cutscenes] HoldToSkip=1`), but the only cutscene tried there is the opening, once, with the test
  switch (below). The comment in `src_pc/repop.ini` and `notes/config.md` still say "not tested": change both once it is.
* Code: `src_pc/cutscene.cpp` only (250 lines, commented). How it works and why nothing is cut: `notes/config.md`, "Skipping a cutscene". In
  short: the game's clock runs up to 30 times faster while a cutscene (Scene +0x7a) moves the Prince; sounds and videos stay in real time.
* The hooks do not ask which game runs. If the main game needs a rule of its own, find the difference in the data rather than testing for the world.
* Decided by the user: hold Space / A for half a second, on by default, `SkipKey` adds one key, credits are never sped up.
* Known and accepted: sound effects without a subtitle (e.g. banging on a door) play to their end after a skip.

## First run in the main game: opening b02f001a (2026-12-25, GOG, one run, log and pictures `out/pctest/m3*`)
* **The opening's video was missing in this run.** We renamed `Videos/DE1_001_CINV_GameIntro.bik` to `.bik.off` in the GOG and the Steam copy on
  2026-12-13 to make tests faster (`Ubi_Logo.bik` too). The user saw a white screen with subtitles instead. Before testing the opening, check that
  the file has its real name again. So nothing is known yet about skipping a cutscene with a video, and the times below may differ with it.
* Works (without the video): the scene ran to its end, the Prince can be played, camera and first tutorial text are there, exit code 0.
* **To fix first: it falls into five parts.** Shots without the Prince (guards, scenery) have no running ActingClip of his, so after 0.3 s the skip
  ends and the clock is normal again for 3 to 8 s. A player has to let go and hold the key again for every part: `g_since`, `g_released` and
  `g_heldSince` start anew each time. For about the first 15 s of the scene, where the video belongs, no skip is possible at all.
  Idea, not tried: once a skip has begun, keep it going while the same scene is in state 3 and the player has no control. The difficulty is
  the reason for the present rule: scenes that contain the fight are in state 3 during the fight as well, and it must not be sped up. So a
  sign for "a fight or the player's control has begun" is needed; test it on Epilogue scenes with intro, fight and outro in one (k5, k8:
  `out/k5c.txt`, `out/k8.txt`), which work today and must not get worse.
* Not done: the same run at normal speed to compare with, sound, a real key.

## What is different in the main game
`notes/main_game_cutscenes.txt` lists all 297 objects with a cutscene the skip can react to (id, name, area, what is in it), made by
`tools/list_cutscenes.py` (5 s). Look for these, most likely trouble first:
1. **Videos in 6 cutscenes** (VideoClip 3811e504; intro b02f001a, 52894000, visions 21e64030, 54be877c, 54be884d, 54be884f). The Epilogue has none,
   so the skip knows nothing about them. A movie plays in real time while the clock runs faster: a scene could end under a movie that goes on.
   Untried: the opening was only run without its video file, the visions not at all. Starting points (Steam): vtable 0xD82E30, start +0x54 = 0x93F0E0, update +0x58 = 0x93A220,
   end +0x5C = 0x93A2E0, movie handle +0xa0, movie host [0xF0E820]+0x28. Simplest way out if it fails: no speed-up while a VideoClip runs, as
   with PopCreditsClip in `MovesPrince()`.
2. **Real autosaves after cutscenes.** No cutscene holds one itself (the list has only M = checkpoint in memory). The game's 73 events that
   write AUTOSAV are in its missions (entry POP0_ROOT / Game Bootstrap), several named after a cutscene: `LR3_SCE_WARRIOR_Outro`, `HC6_CIN_FirstTimeHealing`,
   `DE3_A3_SCE_CIN_Vision5`, `002_MourningKingFightIntro`, `*_FertileGround`. Check that the save is still written after a skip.
3. **Ending** 21e6411f (IntoTheSunset, has the credits clip): the credits must run at normal speed.
4. **Fights** (D): intros and outros as in the Epilogue; also the boss outros and scenes that change the area.
5. Healing a fertile ground (`*_CIN_*TimeHealing`), collapses and chases: does the player really have control when the speed is normal again?
Scenes without the cutscene flag, or without an animation of the Prince, are not sped up. That is intended, but may surprise in the main game.

## How to test (GOG, `D:\Games\Non-Steam\Prince of Persia`; the Steam copy is the user's)
Build: `cmd //c 'tools\build_pc.bat'` -> `out/build/pc/dinput8.dll`. Runner: `tools/pctest.py` (read its docstring); it copies the DLL and data in,
runs windowed, and takes everything out again. Rules: tell the user before a window opens; check that they are not playing
(`tasklist | grep -i prince`); one run at a time; **always `--docs` with a copy**, never the real saves.

Opening of a new main game, skipped by the test switch (starts fine; restore the video first, see above; no save in the folder, so Enter four times leads to a new game):
```
mkdir -p "out/pctest/docs_new/Prince of Persia/Save"
REPOP_TEST_SKIP=1500 timeout 420 python tools/pctest.py --gog dlc 75 --noini --src out/pc_new3 --docs out/pctest/docs_new \
  --press "13:0x0D,18:0x0D,23:0x0D,28:0x0D" --quit --until "AV at" --shots 21,32,40,50,60,72 > out/new.txt 2>&1
```
Log: `out/pctest/gog_dlc.log`, pictures: `out/pctest/shot_<seconds>.png` (both are overwritten by the next run: copy them). The scene starts about
26 s after the start of the game, control comes back at about 65 s. Runs that press keys wait until the computer has been idle for 60 s.
A run without key presses stops at "Press any key"; `/startupmenu:off` does not change that. Loading a main-game save has not been tried with this
runner; the way through the load list is in the docstring of `tools/pctest.py`.

* `REPOP_TEST_SKIP=1500`: as if the key was held from 1.5 s after a cutscene's start. Leave it out for the comparison at normal speed.
* `REPOP_TEST_SCENE=30:14c00002`: 30 s after the first scene update, start the scene of that entity. Its area must be loaded, so use a save
  from there. A scene started like this may lack what the story does before it; compare with normal speed before blaming the skip.
* `REPOP_TEST_TELEPORT="5:x,y,z"` or `"5:@entity"` with `REPOP_MANUAL_MENU=1`: move the Prince 5 s after the save is loaded.
* Log lines: `cutscene <id>: state 2 -> 3` (starts), `3 -> 4`/`4 -> 5` (ends), `cutscene: skipping after`, `cutscene: skipped, normal speed`.
  No `skipping` line although a cutscene plays: flag or ActingClip missing, see `UpdateHook`. No `skipped` line: the scene waits for something in
  real time (a sound, perhaps a video). Several pairs of them: the scene has parts without the Prince.
* Compare per scene, skipped and not: same events in the same order, control and camera back, subtitles gone, save written, exit code 0.

Main-game saves in the user's folder `Documents\Prince of Persia\Save` (copy, never write): area code at file offset 0x2043.
`2026-12-22 10h10m17s Desert` and `10h10m40s Desert` (.DE), `2024-08-21 00h06m25s Canyon` (.CA), `2009-06-06 11h52m31s Desert` (.DE, the largest
file, probably far into the game). For the other areas ask the user for saves.

## Suggested order
Restore the video; the opening at normal speed, then skipped; its five parts (above) -> a fight intro and outro -> a healing (mission with an autosave) -> a vision (video) -> the ending -> then let the user
play on Steam -> remove "not tested" from `src_pc/repop.ini` and `notes/config.md`.
