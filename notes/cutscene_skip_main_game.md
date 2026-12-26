# Handoff: cutscene skip in the main game (written 2026-12-25)

**Start here** to test or fix the cutscene skip in the main game (POP0WORLD). In the Epilogue it is done, merged and tested by the user on Steam
(keyboard, controller, fight intro and outro, credits, quit to menu during a skip).

## State
* The skip is on in the main game too (`unsealed.ini [Cutscenes] HoldToSkip=1`). Tried there: the opening and two
  visions (below). The comment in `src/unsealed.ini` and `notes/config.md` call it hardly tested: change both once it is.
* Code: `src/extras/cutscene.cpp` only (250 lines, commented). How it works and why nothing is cut: `notes/config.md`, "Skipping a cutscene". In
  short: the game's clock runs up to 30 times faster while a cutscene (Scene +0x7a) moves the Prince; speech and videos are stopped, other sounds stay in
  real time.
* The hooks do not ask which game runs. If the main game needs a rule of its own, find the difference in the data rather than testing for the world.
* Decided by the user: hold Space / A for half a second, on by default, `SkipKey` adds one key, credits are never sped up.
* Known and accepted: sound effects without a subtitle (e.g. banging on a door) play to their end after a skip.

## Tried in the main game (2026-12-25, GOG, logs and pictures `out/pctest/v*`; tests with the clip trace)
* Opening b02f001a (v1 normal, v5 skipped): 100 s -> 19 s. The video stops, one hold lasts for the whole scene, afterwards the Prince can be
  played, exit code 0.
* Vision 54be877c (v7 normal, v8 skipped, started with the test switch from a save): video stopped, scene ended, Prince can be played.
* Last vision 21e64030 (v10 normal, v9 skipped): video stopped, 73 s -> 4 s until the last part. That is a loop with a wide shot which waits for
  something the story does; at normal speed it stops there too when started like this. How it goes on in the real ending is not tested.
* **Shots without the Prince** (guards, Elika; 2026-12-26): fast as well since `IsShot` in `cutscene.cpp`. Rule, found in the data: the checkpoint
  that starts the ActingClip also starts a CameraClip. In the scenes the list can read, Elika and enemies who act during a fight have no camera.
  Opening (GOG, s1): 100 s -> 5.6 s with one hold, every clip in the same order as at normal speed (v1), Prince playable, exit code 0. Epilogue fight
  99749675 (s2): normal speed 0.3 s after the fight began, and for the 17 s of it that ran; its outro was not reached.
  The rule reaches 15 main-game scenes (`!` in the list) and one of the Epilogue (d1b5e249, Energize plate: skipped and ended, s5);
  **of the 15 only the opening was seen** (also by the user on Steam, 2026-12-26).
  Look first at b4ab401e `RC5_SCE_CIN_001_TrapsRelease` and 273651d5 `RC1_SCE_SE_014_IntroPuzzle1_FirstTime`: nothing in them moves the Prince.
  Whether he is locked meanwhile is not known (both set an AbilitySetClip on him).
  Teleporting there loads the area (RC5_Petra_LU, seen in t3 and t4), but not these scenes: those of RC are in `MissionLU_RC*_Act2`, loaded only
  while the story is in Act 2. The user's saves: Canyon = the very start, 2026-12-22 Desert = Act 1 (MissionLU_DE2_Act1), 2009 Desert = Act 3
  (Elika is dead). **A save from Act 2 is needed.** Changing the story stage in the Act 1 save (1 -> 2 or 3, with a
  save editor) is not enough: no RC mission is loaded and the scene does not
  appear, also when the Prince is held in RC5 for 8 s and its terrain is there (stage 3, t7; t5 and t6 were too short to tell). When he returns to
  the temple its mission (MissionLU_DE3_Terrace_Act3) loads together with the area (t3), so a longer wait is not expected to help. Presumably the
  missions' progress is saved separately.
  Teleports to a distant area: areas stream in, the ground comes seconds after the Prince, and Elika's rescue takes him back to the old area. Wait
  until the cutscene after loading is over (10 s in the 2026-12-22 save), then repeat the stop every 0.8 s (8 stops at most). The `!` scenes of DE and HC6 are in the areas themselves and may start without one (not tried). 11180000 and 116c8233 come soonest after the opening.
* State 3 alone does not mean that the player has no control: d1b5e249 is in state 3 while it waits for the Prince to enter a zone (seen, s3).
* The engine has a skip of its own that is as good as unused: Scene +0x7c `AllowSkip`, +0x7d / +0x7e from the first / to the last checkpoint (read in
  code, 0x8E4020). In the main game only RC5_SCE_SE_025_FertileGroundHealingEnd and DE3A_A3_SCE_SE_CarryLight have it.
* The user tried the opening on Steam with a real key: video, sound and logo setting work.
* Not done: the videos 52894000, 54be884d, 54be884f.

## What is different in the main game
`notes/main_game_cutscenes.txt` lists the 132 scenes with the cutscene flag (id, name, area, what each checkpoint starts; legend in the script), made by
`tools/research/list_cutscenes.py` (10 s; it names 5 objects it cannot read, among them the cutscenes HC4_CIN_019, LR4_CIN_006 and LR4_SCE_CIN_FightIntro). Look for these, most likely trouble first:
1. **Videos in 6 cutscenes** (VideoClip 3811e504; intro b02f001a, 52894000, visions 21e64030, 54be877c, 54be884d, 54be884f): the skip stops them,
   see `Video()` in `cutscene.cpp` and "Skipping a cutscene" in `notes/config.md`. Vision1..5.bik played outside a scene are not covered.
2. **Real autosaves after cutscenes.** No cutscene holds one itself (the list has only M = checkpoint in memory). The game's 73 events that
   write AUTOSAV are in its missions (entry POP0_ROOT / Game Bootstrap), several named after a cutscene: `LR3_SCE_WARRIOR_Outro`, `HC6_CIN_FirstTimeHealing`,
   `DE3_A3_SCE_CIN_Vision5`, `002_MourningKingFightIntro`, `*_FertileGround`. Check that the save is still written after a skip.
3. **Ending** 21e6411f (IntoTheSunset, has the credits clip): the credits must run at normal speed.
4. **Fights** (D): intros and outros as in the Epilogue; also the boss outros and scenes that change the area.
5. Healing a fertile ground (`*_CIN_*TimeHealing`), collapses and chases: does the player really have control when the speed is normal again?
Scenes without the cutscene flag, or parts with neither an animation of the Prince nor a shot of somebody else, are not sped up. That is intended, but may surprise in the main game.

## How to test (GOG copy)
Build: `cmd //c 'tools\build_pc.bat'` -> `out/build/pc/dinput8.dll`. Runner: `tools/pctest.py` (read its docstring); it copies the DLL and data in,
runs windowed, and takes everything out again. Rules: tell the user before a window opens; check that they are not playing
(`tasklist | grep -i prince`); one run at a time; **always `--docs` with a copy**, never the real saves.

Opening of a new main game, skipped by the test switch (no save in the folder, so Enter four times leads to a new game):
```
mkdir -p "out/pctest/docs_new/Prince of Persia/Save"
UNSEALED_TEST_SKIP=1500 timeout 420 python tools/pctest.py --gog dlc 75 --noini --src out/pc_new3 --docs out/pctest/docs_new \
  --press "13:0x0D,18:0x0D,23:0x0D,28:0x0D" --quit --until "AV at" --shots 21,32,40,50,60,72 > out/new.txt 2>&1
```
Log: `out/pctest/gog_dlc.log`, pictures: `out/pctest/shot_<seconds>.png` (both are overwritten by the next run: copy them). The scene starts about
26 s after the start of the game, control comes back at about 65 s. Runs that press keys wait until the computer has been idle for 60 s.
A run without key presses stops at "Press any key"; `/startupmenu:off` does not change that.

Loading a main-game save: one copy in the `--docs` folder and `--press "13:0x0D,18:0x28,21:0x0D,26:0x0D,31:0x0D"` (Load game, first entry; in the game at
about 32 s). `UNSEALED_TEST_SCENE=22:54be877c` then starts the vision at about 52 s (2009 Desert save).

* `UNSEALED_TEST_SKIP=1500`: as if the key was held from 1.5 s after a cutscene's start. Leave it out for the comparison at normal speed.
* `UNSEALED_TEST_SCENE=30:14c00002`: 30 s after the first scene update, start the scene of that entity. Its area must be loaded, so use a save
  from there. A scene started like this may lack what the story does before it; compare with normal speed before blaming the skip.
* `UNSEALED_TEST_CLIPS=1`: log every clip of the cutscenes as it starts and ends (states: 2 runs, 4 over, 5 its part of the scene is over).
* `UNSEALED_TEST_TELEPORT="5:x,y,z"` or `"5:@entity"` with `UNSEALED_MANUAL_MENU=1`: move the Prince 5 s after the save is loaded.
* Log lines: `cutscene <id>: state 2 -> 3` (starts), `3 -> 4`/`4 -> 5` (ends), `cutscene: skipping after`, `cutscene: skipped, normal speed`.
  No `skipping` line although a cutscene plays: flag or ActingClip missing, see `UpdateHook`. No `skipped` line: the scene waits for something in
  real time (a sound, perhaps a video). Several pairs of them: the scene has parts in which nobody acts.
* Compare per scene, skipped and not: same events in the same order, control and camera back, subtitles gone, save written, exit code 0.

Main-game saves in the user's folder `Documents\Prince of Persia\Save` (copy, never write): area code at file offset 0x2043.
`2026-12-22 10h10m17s Desert` and `10h10m40s Desert` (.DE), `2024-08-21 00h06m25s Canyon` (.CA), `2009-06-06 11h52m31s Desert` (.DE, the largest
file, probably far into the game). For the other areas ask the user for saves.

## Suggested order
The `!` scenes of the list (above) -> a fight intro and outro -> a healing (mission with an autosave) -> the ending -> then let the user
play on Steam -> remove "not tested" from `src/unsealed.ini` and `notes/config.md`.
