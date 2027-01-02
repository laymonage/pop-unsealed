# Testing

`tools/pctest.py` starts the game with the mod, watches the loader's log, presses keys, takes pictures and removes everything again. Its docstring lists the options.
`tools/scenarios/*.sh` (Git Bash) are ready-made runs: the settings are environment variables, described at the top of each script.

| Script | What it does | Needs |
|---|---|---|
| `king_fight.sh` | new game up to the King's first fight, which starts after about 10 s | nothing |
| `opening.sh` | opening of the Epilogue, `MAIN=1`: of the main game | nothing |
| `from_save.sh` | loads a saved game, optionally goes somewhere or starts a scene | a folder with saved games |
| `switch_games.sh` | Epilogue, main game's Load page, Epilogue again, optionally with a fight in each visit; `NEW=1`: Epilogue, then a new main game | a folder with saved games |

`tools/test_fights.py` puts the player before a fight to try it by hand. `tools/dumpinfo.py` reads the crash dumps from `<game>\unsealed\logs`.

## Rules

* The mod must not be installed in the game folder during a run (`tools/install_pc.py uninstall`), and no `unsealed\logs` folder may be there. Pass `--docs` (the scenarios do), or
  the game saves into your real saved games.
* Runs stay in the background, also those that press keys, click, or take pictures: the game gets its keys, its mouse, and its focus from `pctest.py`, not from Windows
  (`src/core/testinput.cpp`), so you can go on working. Your own keyboard and mouse do not reach the game, controllers do. One run at a time.
* `--realinput`: the real keyboard and mouse instead, for changes of the focus, `[Display] PauseInBackground`, or the input itself. Full screen, `base`, and builds without
  `testinput.cpp` need it too (the first two take it by themselves). The game must then be in front. Before a run that presses keys or takes over 2 minutes a small
  window (`tools/idle_prompt.py`) asks: Enter starts it at once, 60 s without input as well, Esc or closing the window cancels it.
* `--ubisoft` (scenarios: `GAME=--ubisoft`): exit Ubisoft Connect before. The run starts it, because the game gets the test variables only through it, and closes it afterwards.
  Its exe has Steam's code, so it is no replacement for a run on GOG.
* End runs with `--quit` and look for exit code 0: several faults only showed when the game closed.
* Test both builds. The DLL finds its addresses by pattern, and some faults exist in one exe only (`src/extras/gog.cpp`).
* When a scene looks out of step after a teleport, suspect the teleport first: dropping the Prince from 1 m was once taken for a deadly fall, and Elika's rescue delayed the scene.
* The intro of the King's first fight does not start by itself after a teleport to the slide: `DLC_01_SCE_ElikaPursuit02` switches on the slide's trigger, and only the pursuit through the triggers
  `ElikaPursuit_Start01` to `03` gets there. `king_fight.sh` starts the intro's scene (d38e856a) itself. Against the old way through the triggers (GOG, one run each) the log of the fight's start is the same.
  `ROUTE=1` tests the real chain: it stops at the triggers and starts nothing itself. Stops 0.4 s apart are too quick for it, 0.5 to 3 s as in the script work (GOG, two runs).
* `install_pc.py` hard-links the forges. Never write into a folder of converted forges that is installed somewhere: convert to a new one (`--out`).
* `pctest.py` takes only the first `--press` and `--clicks`: a scenario that has its own cannot be given others.
* A change of the converter is best checked by comparing its output with the one before, file by file.

## Recording a play-through

`python tools/route.py start GAME_DIR` starts a game folder with the mod in it and records the session (`src/core/routelog.cpp`), as material for automatic play-throughs:
the Prince's place and movement mode up to five times a second, noclip and free camera, the state changes of every scene (with entity id), fights with the enemy's id,
and a copy of every saved game. F8 marks a place where something looks wrong, with a picture. Everything is in `GAME_DIR/unsealed/route/<date time>`; the saved games are kept in
`route/docs`, apart from the real ones. `python tools/route.py show GAME_DIR` sums the sessions up.

* Seen on GOG (2026-12-31): a loaded save with noclip, a fight, the opening, copied saves, marks, and a play-through of the whole Epilogue with the PS3's files.
* What was flown with noclip is marked `n`: it gives places to teleport to, but the scenes that a trigger on the way starts may be missing.
* `region` only names what the loader mounts at the start, not the area the Prince is in.

## Playing a recording back

`INI=",Display.MaxFPS=164,Engine.VerticalSync=0"` in front of it adds settings (without the second the frame rate stays at the screen's). `python tools/route.py test epilogue all DATA` plays the whole Epilogue back in 20 parts, one after the other; `1,2,..` instead of `all` only some. The routes are in `tools/routes/epilogue`, text files with the places and what must
happen. Their saved games are downloaded from the pre-release `build-files` at the first test (`URL` and `SHA256` in `route.py`). A recording of your own works the same way: `test SESSION 1,2,.. DATA`, and `parts SESSION` lists its parts (`src/core/routeplay.cpp`, the kinds of places
are explained there). Each part loads its saved game, goes the recorded way with OneHitKill and NoDamage on, and must have the same cutscenes, number of started fights, and autosaves as the recording, and all its small
scenes. `export SESSION NAME` makes the routes and the zip of saved games from a recording. The recordings themselves stay in `out/`: they contain saved games, which are not committed.

What the replay does itself, with the buttons of the game (`src/core/routehands.cpp`): rings, cranks, and the energize plates that he took from solid ground. Not tested by it: running, jumping, and climbing between the platforms, the
green plates, and the energize plates that he reached from a wall run or while sliding.

`--speed 3` runs the game three times as fast between the fights. Fights, the arrival of an enemy, and cutscenes stay at normal speed. All cutscenes are skipped, so the tests also test the skip.

`--fastfights` is for quick checks of the way, the loading, and the story, not before a release, because the fights are hardly tested with it: half a second after a fight has started the enemy dies, wherever the Prince is (`UNSEALED_TEST_HIT`).
The arrival of an enemy, the shape-shift, and the struggles with the King still take their time. The two immune enemies get what a real hit does to them with OneHitKill: the Warrior changes, and the King of the Ballroom is put in front of the
ledge or the throne and the struggle starts. Two things this needed (GOG addresses):

* `DuelGoal_OnDamage` (0x7FEFC0) ignores hits while the enemy is in some states, 131 in a row in the Alleyway. `DuelGoal_ApplyDamage` behind it does not ask.
* The struggle (`Struggle_Init`) takes what is behind the King from his interface (slot 0x1ec, type at +0x30). Only the state in which he is thrown (0x8260A0) copies it there from the actor's +0x140; without the copy it is refused.

A part that passes had everything happen that it should. That the way there made sense is not checked: watch it once after a change of the routes or of the replay.

What made parts fail although the game was fine:

* A loaded game goes on from the last checkpoint and not from where it was saved. `route.py` learns the place (`checkpoints.json` next to the recording).
* A trigger that he only touched at its edge does not count each time (Alleyway, third enemy: the box of `b36bdca5` ends 0.3 m beside the recorded way). Where an enemy was called he goes 1.5 m to each side as well.
* Put next to a swing bar he grabs it, and no key gets him off. After 25 s the test ends ("STUCK on a bar"), the place is learned (`bars.json`) and left out, and the part starts once more.
* Put on a platform far below out of the air he counts as fallen. He goes back to the last platform first (see Noclip in `config.md`).
* On an energize plate E has to be pressed while it holds him, about a second, and again on each plate that the flight leads to.
* The replay is quicker than the recording, and the credits end the game: in the Ballroom a scene that starts when another one is over (`ea7bc6a9`) did not always get its turn. Before the last cutscene he waits until it is ready.
* A short scene can go from state 2 to 4 within a frame, without 3: it counts as started from 2 on.
* Do not kill `pctest.py`: it takes its files out of the game folder at the end, and the next test does not start with them in it. Stop `route.py`, then the game.

`pctest.py` got `--loadsave`, `--comboafter`, and `--combowhile` for this, explained in its head.

## Environment variables of the loader (tests only)

| Variable | Effect |
|---|---|
| `UNSEALED_MANUAL_MENU=1` | the loader does not press through the menus by itself |
| `UNSEALED_TEST_INPUT=name` | keys, mouse, and focus come from this shared memory, pictures go into it (set by `pctest.py`, not with `--realinput`) |
| `UNSEALED_TEST_ACTIONS=1` | logs the game's actions (`controller.md`) as they go on and off, and whether the game sees a controller |
| `UNSEALED_TEST_DOCS=dir` | documents folder (set by `--docs`) |
| `UNSEALED_TEST_PROFILE=name` | the player's profile (options, unlock codes, finished game) comes from and goes to `HKCU\Software\pop-unsealed-test\name`; a new name = never played. `--docs` alone still uses the real profile. Delete the key afterwards |
| `UNSEALED_TEST_SPEED=N`, `_SPEEDSECS=S` | game N times faster, only for the first S seconds; fights, the arrival of an enemy, and cutscenes stay at normal speed |
| `UNSEALED_TEST_STEPS=1` | logs every 2 s how often each place of `Display.FixHighFPS` ran and its last value, and how many seconds physics went on, also with the setting off |
| `UNSEALED_TEST_TELEPORT="s:x,y,z;s:@entity;s:!entity"` | moves the Prince s seconds after he exists; `!`: starts the scene of that entity instead. `+s`: s seconds after the stop before it or the end of the last cutscene, whichever is later (the first one after New game waits for the opening); better than fixed times. In the main game too, with `UNSEALED_MANUAL_MENU=1`; the area around the target loads by itself, but he falls until it is there: repeat the stop |
| `UNSEALED_TEST_SCENE=s:entity` | starts the scene of an entity |
| `UNSEALED_TEST_SKIP=ms` | as if the skip key was held from that long after a cutscene's start; 0 = at once |
| `UNSEALED_TEST_CLIPS=1`, `UNSEALED_TEST_DUELLOG=1` | more log: clips of cutscenes; fights and every change of a spawner (`spawner` lines) |
| `UNSEALED_TEST_DAMAGE=N` | damage to enemies times N |
| `UNSEALED_TEST_HIT=ms` | hits the enemy of a fight that often, without the Prince; meant for `Trainer.OneHitKill=1`, without it 10 damage each |
| `UNSEALED_TEST_ELIKAUP=1`, `UNSEALED_TEST_GOTOELIKA=dist` | Elika does not start a fight knocked down; go to her |
| `UNSEALED_TEST_CLASH=letters`, `_CLASHMAX=dist` | forces charges, one letter each (`notes/clash.md`, `src/fight/clash.cpp`) |
| `UNSEALED_TEST_LEDGE=...`, `UNSEALED_TEST_SHIFTWALL=1` | start of a ledge struggle; a won wall struggle counts as well |
| `UNSEALED_TEST_SHIFT=s` | shape-shift every s seconds; negative: only the Warrior |
| `UNSEALED_TEST_DEFLECT=1` | as if the Prince guarded whenever he is hurt |
| `UNSEALED_TEST_SMOKEOFF=1`, `UNSEALED_TEST_NOSHADERS=1`, `UNSEALED_GRAPHS=0` | without that part of the port, to compare |
| `UNSEALED_TEST_SHADERCOMPILE=N` | compiles every N-th shader in the game and compares it with the pack |
| `UNSEALED_TEST_CREDITS=1`, `UNSEALED_TEST_CREDITSFROM=N` | the Epilogue's credits in the main menu; the list starts at its entry N |
| `UNSEALED_TEST_TRACKALL=1`, `UNSEALED_LOC_SELFTEST=ms`, `UNSEALED_OBJTRACE=file`, `UNSEALED_TEST_CRASH=ms` | tracks all spawners; checks the texts; extents of read objects (`tools/research/pcobjcmp.py`); a crash on purpose |
| `UNSEALED_TRACE_MOVERS=1` | logs the wall blobs: position every 2 s, every start (`mover`, `blob` lines; the recompiled 360 game writes the same) |
| `UNSEALED_TEST_ROUTE=1` | records the session, see above |
| `UNSEALED_TEST_REPLAY=file`, `UNSEALED_TEST_REPLAYSPEED=N` | plays a way back, one place per line (`src/core/routeplay.cpp`; `route.py test` writes the file); N m/s on solid ground, 10 without it |
| `UNSEALED_TEST_OVERLAY=file` | loads Steam's `GameOverlayRenderer.dll`, which Steam does only when it starts the game; also needs `[Steam] Overlay=1` |
| `UNSEALED_TEST_LOADSAVE` | does not work; use `from_save.sh` |
