# Testing

`tools/pctest.py` starts the game with the mod, watches the loader's log, presses keys, takes pictures and removes everything again. Its docstring lists the options.
`tools/scenarios/*.sh` (Git Bash) are ready-made runs: the settings are environment variables, described at the top of each script.

| Script | What it does | Needs |
|---|---|---|
| `king_fight.sh` | new game up to the King's first fight | nothing |
| `opening.sh` | opening of the Epilogue, `MAIN=1`: of the main game | nothing (`MAIN=1` presses keys) |
| `from_save.sh` | loads a saved game, optionally goes somewhere or starts a scene | a folder with saved games, presses keys |

`tools/test_fights.py` puts the player before a fight to try it by hand. `tools/dumpinfo.py` reads the crash dumps from `<game>\repop_logs`.

## Rules

* The mod must not be installed in the game folder during a run (`tools/install_pc.py uninstall`), and no `repop_logs` folder may be there. Pass `--docs` (the scenarios do), or
  the game saves into your real saved games.
* A run that presses keys needs the game in front; without key presses it may stay in the background. One run at a time.
* End runs with `--quit` and look for exit code 0: several faults only showed when the game closed.
* Test both builds. The DLL finds its addresses by pattern, and some faults exist in one exe only (`src_pc/gogfixes.cpp`).
* When a scene looks out of step after a teleport, suspect the teleport first: dropping the Prince from 1 m was once taken for a deadly fall, and Elika's rescue delayed the scene.
* Teleports into the King's arena must touch the ElikaPursuit triggers on the way, or the intro never starts.
* `install_pc.py` hard-links the forges. Never write into a folder of converted forges that is installed somewhere: convert to a new one (`--out`).
* A change of the converter is best checked by comparing its output with the one before, file by file.

## Environment variables of the loader (tests only)

| Variable | Effect |
|---|---|
| `REPOP_MANUAL_MENU=1` | the loader does not press through the menus by itself |
| `REPOP_TEST_DOCS=dir` | documents folder (set by `--docs`) |
| `REPOP_TEST_SPEED=N`, `_SPEEDSECS=S` | game N times faster, only for the first S seconds |
| `REPOP_TEST_TELEPORT="s:x,y,z;s:@entity"` | moves the Prince s seconds after he exists |
| `REPOP_TEST_SCENE=s:entity` | starts the scene of an entity |
| `REPOP_TEST_SKIP=ms` | as if the skip key was held from that long after a cutscene's start |
| `REPOP_TEST_CLIPS=1`, `REPOP_TEST_DUELLOG=1` | more log: clips of cutscenes, fights |
| `REPOP_TEST_DAMAGE=N` | damage to enemies times N |
| `REPOP_TEST_ELIKAUP=1`, `REPOP_TEST_GOTOELIKA=dist` | Elika does not start a fight knocked down; go to her |
| `REPOP_TEST_CLASH=letters`, `_CLASHMAX=dist` | forces charges, one letter each (`notes/clash.md`, `src_pc/clash.cpp`) |
| `REPOP_TEST_LEDGE=...`, `REPOP_TEST_SHIFTWALL=1` | start of a ledge struggle; a won wall struggle counts as well |
| `REPOP_TEST_SHIFT=s` | shape-shift every s seconds; negative: only the Warrior |
| `REPOP_TEST_DEFLECT=1` | as if the Prince guarded whenever he is hurt |
| `REPOP_TEST_SMOKEOFF=1`, `REPOP_TEST_NOSHADERS=1`, `REPOP_GRAPHS=0` | without that part of the port, to compare |
| `REPOP_TEST_SHADERCOMPILE=N` | compiles every N-th shader in the game and compares it with the pack |
| `REPOP_TEST_CREDITS=1` | the Epilogue's credits in the main menu |
| `REPOP_TEST_TRACKALL=1`, `REPOP_LOC_SELFTEST=ms`, `REPOP_OBJTRACE=file`, `REPOP_TEST_CRASH=ms` | tracks all spawners; checks the texts; extents of read objects (`tools/pcobjcmp.py`); a crash on purpose |
| `REPOP_TEST_LOADSAVE` | does not work; use `from_save.sh` |
