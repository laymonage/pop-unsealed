# Gaps between the Xbox 360 Epilogue and the port

**State on 2026-12-26: no known gap that a player would notice is open.** This page is the summary. Below "History" is the diary of the searches: do not read it from start to end,
search it for an address, a class or a source file. Statements there can be outdated; this summary and `data/tu_functions.tsv` count.

* Is a TU function dealt with? `python tools/research/tu_account.py show ADDR`, or search `data/tu_functions.tsv` for the address. Every new and modified function has a verdict.
* Deliberate differences: `differences.md`. TU = 360 title update (`out/x360/tu.pe`), disc = 360 disc build, whose code the PC exe matches.

| Left out (known, no effect seen) | Where |
|---|---|
| Achievements | section 9 |
| Deaths and play time of the Epilogue counted apart (825FDF30, 82653318, 82653378); the port adds them to the main game's | fourth search |
| Skins unlocked at 1001 light seeds (8266AB80); the setting `UnlockSkins` instead | `config.md` |
| End of an interaction's outcome: straight on to the next attack (826D2598) | third and fourth search |
| Original point of a hit (8273BB28), gap W | fifth search |
| The Prince's guard variants of the charge stop (J), practically unreachable | third search |

**Seen too little so far** (for the full play-through): a main game fight after a visit to the Epilogue; the area conversations after loading a save; GOG from start to end;
languages other than English; the turn before a complex attack (log only); whatever is marked "read only" in the rechecks.

| Part of the history | What is in it |
|---|---|
| Sections 1-9 | first search: smoke, credits, rules, hurt and deflect events, difficulty table, sounds; all ported except 9 |
| Second to fifth search | gaps A to W; all ported except the table above |
| Recheck, rows 2 to 11 (row 1: section A) | **what was really seen in play or in the log**, faults of the port found on the way |
| Account for every new function | how the table of verdicts was made and how sure it is |

# History

First search, 2026-12-24, at commit 855353b: static reading unless it says otherwise. "Inferred" marks what a player would notice but nobody has seen.

## 1. Shape-shift smoke: the cause of `differences.md`

The effect `FX_DLC_ShapeShifter_Loop` (eab670e7) hangs on "the duel's current enemy": its operator eab670ed has target type 4, which TU 826F0B28 reads
from duel manager +0x3b0. That slot is empty between the removal of the old enemy and the arrival of the new one.

* Every update, the engine asks whether an effect is finished: TU 823FAC48, called from 82443D40, which then removes it. An operator that wants a target
  (vtable +0x44) but gets none (+0x40) finishes the effect.
* **New in the TU:** first it asks vtable +0x48. If that returns 1, the missing target is ignored (823FAD60-823FAD74; the disc twin 823DAEC0 has no such call).
  The base class returns 0. `FXPopTargetEntityOperator2` (TU-only class e815c799) returns its byte +0x24 (826CAA40), and that byte is 1 here.
* **PC:** the same function is **0x977ED0** (`this` = effect instance, returns 1 = finished; one caller, 0x9B9CEB). It has no such call, and the PC operator's
  vtable (0xD6BD30) has no such slot. `classes_ser.cpp` reads only the parent part and drops the byte (log: "read 17 of 18 bytes").

So the smoke is meant to survive the time without an enemy, and on PC it cannot. Skipping the entrance (`a[0x25b] = 0`) shortened that time and hid the
symptom. Whether the 360 really waits 3.7 s is still not seen; that its smoke survives such a wait follows from the code.

Only one other effect has the flag: `FX_Disparition_Boss_V02` (4a9f4000), in the Hammam's `DLC_05_BBL_SCE_SSFight_Intro` (9a581889). It probably ends early too.

**Done 2026-12-24 (`src/world/effects.cpp`), seen on screen.** Simpler than the plan below: our class's vtable slot +0x44 ("wants a target") answers no for
flagged operators, but only while 0x977ED0 runs. The flag is the byte that stays in the object's blob. Area 10 on GOG: the slot is empty for about 0.2 s, the
smoke lasts the whole 3.7 s of the entrance and then ends. `UNSEALED_TEST_SMOKEOFF=1` gives the old behaviour. Also run in areas 3, 5, 8 (GOG) and 10 (Steam).
The Hammam's effect (4a9f4000) now goes on without a target too.

**Hammam intro, seen on screen 2026-12-24 (GOG):** the Hunter lands, the smoke covers him, the Warrior stands there when it clears. The scene's animations last 16.33 s,
the FXClip starts at 15.5 s, the Warrior comes at 16.4 s and the effect then gets its target. The user saw the smoke 5.5 s too early: that was the fight picker, not the
game. It dropped the Prince into the arena from 1 m up, which counted as a deadly fall from the save's height; Elika's rescue made him and her start the scene 5.5 s late,
the engine set the Hunter back to match, and the FXClip kept its time. Two normal play-throughs (logs of 2026-12-21) have no such delay. Not the frame rate: animation,
game and real time run alike. For scripts: `UNSEALED_TEST_TELEPORT="5:-14.89,30.33,-136.10"`, not `5:@953a0001`. The picker's save is from before the three levers, so the corruption is not drained.

**First plan:** hook 0x977ED0 and repeat its loop, but do not count a missing target for flagged operators. Instance +0xac = array of 0x20-byte entries,
+0xb0 & 0x3fff = count, entry +4 = FXTargetEntity, its +0x14 = operator. Keep the function's last test (instance +0xc, when bit 4 of +0xb4 is set). The PC
operator is 0x24 bytes, so there is no room for the flag: remember flagged objects when they are read, or compare ids. Then take out `a[0x25b] = 0`.
**Test:** area 10 recipe in `differences.md`; the smoke must stay from "shift: loading" until the new enemy is there, and must then end (FX rule e3258b4f).

### Resolved: the new enemy of a shape-shift skipped his entrance (2026-12-23 to 2026-12-24)

In areas 5 and 10 the level lets the new enemy play his fight entrance (actor +0x25b, TU +0x360), so the Hunter comes about 3.7 s after the Warrior has gone.
We had switched that off, because the entrance could be seen without any smoke. The real fault was the smoke: the engine ended it as soon as there was no enemy
to hang on, and the TU's exception for this effect was missing on PC. `src/world/effects.cpp` adds it; the smoke now covers the entrance and the skip is gone.
Still only read, not seen: that the 360 waits just as long. Details: section 1 of `remaining_gaps.md`.

Test: area 10, `UNSEALED_TEST_SHIFT=-6`, `UNSEALED_TEST_TELEPORT="5:@9a8e4720"`, `pctest.py --shoton "shift: loading"`; `UNSEALED_TEST_SMOKEOFF=1` = without the fix.

## 2. Epilogue credits

`DLCCreditsAddon` (e77f4b5e) lists four Credit objects: eaeb1861 (the "PRINCE OF PERSIA: EPILOGUE" team), e77f4b64 (testers), eaeb186f (voice talent),
0d21c001 ("IN LOVING MEMORY OF FARAH", the donkey joke).
* TU 82681020 sets menu handler +0x101 when the addon exists; 82671728 then takes the list from addon+8 instead of CreditManager (`[82E08AD8]`+8).
* The ending `DLC_11_SCE_Final_Cin` (d9d6ca85) has a PopCreditsClip. `src` has no credits code, so PC should show the main game's list. Look at it first.
* PC places to start: PreGameCreditsMenuHandler (99ff0169) used at 0x69BEFA, 0x6A0A25, 0x6C1521, 0x6C259A, 0x6C25EA, 0x6C6467, 0x6C64DE, 0x6CE7D4;
  CreditManager (4ee25132) at 0x83F9E1, 0x869CAF, 0x88EF44; PopCreditsClip (1883c49f) at 0x6C0271, 0x6D2E14, 0x6D4BE1.

**Ported 2026-12-24 (`credits.cpp`).** As read, the TU swaps the list on every credits page once the addon is loaded. We do it only for the page that the
ending's PopCreditsClip opens (it sets page +0x9c, 0x6C2590); Extras > Credits stays the main game's, on the user's wish. The list was seen on screen through
Extras (now `UNSEALED_TEST_CREDITS=1`), and Extras without the switch shows the main game's. The credits after the real ending: see row 10 at the end.

## 3. Rules stay switched off (`EnableGraphRuleExecution2`)

These executions disable a graph rule while they run. The TU class remembers the rule's state at the start (8218A720) and puts it back at the end (8218A780).
On PC the start works (0x846090) but the end is an empty function (vtable 0xD76260 slot 14 = 0xA60A60), and we drop the "restore" byte.
All 8 uses in the DLC are "disable" with restore = 1:

| Used by | Rules switched off |
|---|---|
| `DLC_Music` abd54000 | b1a80023 (music graph da22e3a4) |
| `Wall Struggle` e6040001 | 7bb68497, 7bb68498 (voice graph 0d4bc26a) |
| `DLC_POP0_Disable_Rule` e2fd8091 | 32c24007, 6e928006, 6e928007, 32c24004 (tutorial graph 14a38039) |
| rule book e2fd808a | 32c24007 |

The rules themselves belong to the main game and were not looked at. Not known: whether a load, a respawn or switching games resets them. If not, they could
also stay off in the main game after switching through the Bonus content menu; check that first.
**To port:** hook start and stop of this class only for our objects: remember rule +0x1c bit 3 as stored by the TU (PC tests bit 4 of byte +0x1c at
0x8460C5), restore it at the stop.

**Done 2026-12-24 (`graphs.cpp`, `InstallGraphHooks`).** Log: rules go off and come back, also when nested. Graph::Reset switches all rules on again, so
nothing leaks into the main game. Saves made with older builds may still hold rules that are off.

## 4. Enemy reaction to "opponent hurt" (duel event 0xd, OpponentHurtBeg)

TU 82742D28, case at 8274326C: when the DLC world is active (duel manager +0xba2, set in 82730F88) it only hides the prompt and returns (827432C8). The
disc (8271366C) and PC go on: clear the attack chain (goal +0x3c, +0x3b0 = -1), set the wait timer, call 826F1A08(1) and 826CB598.
Our event hook in `shapeshift.cpp` handles only event 27. Small to port: do the first part, then return, in the Epilogue.

**Done 2026-12-24 (`duelevents.cpp`).** Runs without problems; no visible difference was looked for.

## 5. Deflect prompt with slow motion (duel event 0x41, OpponentMustDeflect)

* TU 8272D458 (no disc twin; the disc function in its place, 826FAC70, lacks this part): on entering a hurt state, under conditions on the Prince
  (virtual call +0x194) and the opponent (+0x354, +0x458), it sends 0x41 and starts slow motion 823C56C8. The speed 0.4 is DLCGameplaySettingsAddon +0x34.
* Handler 827434F8: with the DLC flag (8274359C) the prompt (button 0xc) also shows when the Prince's +0x194 call is true and the attack type is not 4 or 5.
* Not decoded: what +0x194 means, and which fighter is hurt. Do that before porting. It may be the clash's follow-up, see `clash.md`.

**Ported 2026-12-24 (`duelevents.cpp`).** The Prince is hurt while he guards and the enemy has a current attack: 0x41 is sent and time slows. Seen with the King
on GOG: prompt, slow motion, prompt gone (never pressed in time). That run used `UNSEALED_TEST_DEFLECT=1`, which counts the Prince as guarding. On Steam (area 10) the prompt also came without the switch.
The same file pauses the enemy's state timer during interactions (826FE710) and lets Elika come on foot (82732C90; not seen in a run).

## 6. Epilogue difficulty table (`DLCGameplaySettingsAddon` dec10069)

TU 82693698 stores the addon at PopGameplaySettings (`[82E09508]`)+0x394; 8263AAB8 then returns row addon+0x38+36*level instead of settings+0x24c+36*level.
The main game's table is the same on PC and 360. Columns: +0, +4, +8..+0x14, +0x18, +0x1c, +0x20.

| Level | Main game (used on PC now) | Epilogue |
|---|---|---|
| 0 | .35 .35 / 1 5 15 5 / 0 / .2 / 2.5 | .35 .35 / 1 5 15 5 / 0 / 0 / 2.5 |
| 1 | .25 .2 / 0 0 0 0 / 15 / 1.0 / 2.5 | .4 .25 / 10 10 10 2 / 0 / .3 / 2.5 |
| 2 | .35 .25 / 2 5 15 5 / 0 / .2 / 2.5 | .4 .3 / 10 10 10 2 / 0 / .2 / 2.5 |
| 3 | .4 .3 / 0 5 15 5 / 0 / .1 / 2.5 | .45 .3 / 2 5 8 3 / 0 / .1 / 2.5 |
| 4 | .45 .35 / 0 5 15 5 / 0 / 0 / 2.5 | .45 .3 / 2 5 5 3 / 0 / 0 / 2.5 |

* +0, +4: game speed in complex attacks (827206F0; +4 for type 5). +8..+0x14: weights of the enemy's four reactions to being attacked while he returns to waiting
  (event 55, 826FE568). +0x18: hits needed before he may react (82706090). +0x1c: part of a check for nearly full health (826D4928), not decoded.
* Level 1 changes most: on PC the enemy practically never reacts there (weights 0, threshold 15). Which menu setting is level 1 was not checked.
* Also in the addon: an id list at +0x20 (3 2 5 10 9 8 6) that replaces settings +0x70 (82665028, meaning unknown), +0x34 (gap 5), and values without a known reader.
* **To port:** simplest is to swap the 5 rows in PC's settings object while the Epilogue is active and put them back when switching games.

**Done 2026-12-24 (`settings.cpp`)**, by serving the addon's rows; the log shows the Epilogue's table.

## 7. Sounds

* 473787 (BAO_0x0047378a) and 473ccd (BAO_0x00473cd0), used by BAO_0x00475c27 in the Ballroom, are missing in all 5 languages. The data is only in the 360
  main game's streams, so the converter would need the 360 disc as a source. What they say is not known.
* BAO_0x0045eeb6 (layered memory sound) is not converted, and it does have a user: BAO_0x0045eeb7 in the Hammam. `clash.md` used to say "no user found".
* What they are: 2 of the 20 whispers (2.8 s and 3.2 s, 5% weight each) in the random container BAO_0x00475c27, played by `DLC_11_SCE_SE_12_13_Whispers`. Its
  trigger `DLC_11_TRG_SE_12_13` (1109, 43, -110) is at the checkpoint just after the King's last arena. No subtitle found that belongs to them. 0045eeb6: cutscene `DLC_05_CIN_Intro_5th_Power`.
* **Converted 2026-12-24**: the first two from the 360 main game's streams, 0045eeb6 as a copy of the PC sound 00477796. Not listened to.
* 1,196 DLC stream files are not converted because no DLC header references them.

## 8. Smaller and unclear

* **Hint `DLC_TUT_MK_WEAK`** ("Only Elika Attacks will weaken The Mourning King..."): the text is there, its trigger was not found, it is never shown.
* **`PlayVocalizationExecution2`**: byte +0x88 gives the queued line category 4 instead of 0 (825FE950 -> 82822398). 8280E6C0 lists the characters who are speaking
  and can leave out single categories; the disc build has the same test (827D439C). An earlier version of this note said "plays directly, not through the
  listeners": wrong. Who calls 8280E6C0 was not traced. Not ported.
* **BlockHit (0x2b)**: covered by `struggle.cpp`. **826F5520**: practically covered by flag +0x25f. **826FE710**, **82732C90**: ported, see gap 5.
* **Duel packs** (`DLCBehaviorAddon`, 826C0780): **ported 2026-12-24** (`actions.cpp`, `SetupHook`): the fighter's pack is replaced when he is set up for the duel.
  The Prince's (b6d041ae: reach 4.75 -> 5.25, three other actions, answers to clash attacks) ran with the King and in the Hammam. The common soldier's (MonsterX,
  b6d043c5: two clash attacks, changed attack flags) has **never been loaded in a run**. Elika's (b6d04219) has the main game's values and is left alone.
* **King's WeakStateData**: reader found later, see D in "Second search".
* **Respawn of a dead enemy** on EnemySpawnEvent (`duel.cpp`, near the flags): not ported; only reachable in area 5 and probably never happens.
* Options menu: the TU nudges slider values by 0.005 (82647BA8, 82654320); **not negligible, it stores a flag: see N in "Third search"**. Xbox presence text (82675368): not needed on PC.

## 9. Left out on purpose

Achievements: 12 PopAchievement* conditions, graph addon e6128005, counters in DLCGamePlayAddon, DLCGameStageEvent. The stage event seems to serve only them.

* **Bug of the GOG exe, fixed (2026-12-25, `gog.cpp`):** closing the game during the Epilogue's opening crashed (0xC0000005, GOG 0040787b).
  OperatorBillboardViewPlane (GOG 0x9855B0) reads the camera singleton [0xF454A0] on a worker thread after it has been destroyed. The Steam exe
  has a null check there (0x985AE8, then no rotation); the DLL adds the same one to the GOG exe. The code pattern does not occur in the Steam exe.
  Quit at 22 s: crash with an older build, exit code 0 with the fix; also 0 at 18 s and 30 s.
* **Open, the game's own fault: a crash on closing the game, seen once (2027-01-01, GOG, in the Ballroom, with the PS3's files):** 0xC0000005, a jump to 0 from GOG 0x91DDD8, when `pctest.py` closed the window at the end of part 19.
  In the last frame the cleanup of the views (GOG 0x84D4F0 -> 0x4B7EB0 -> 0x4AE150) frees the only view and takes it off the list [0xF0E854] after that. The job `Graphic::UpdateEntitiesCullingFlags` (GOG 0x91DD90, Steam 0x91D820) goes
  through the same list on another worker thread, and the cleanup does not wait for it. Between the two steps it calls a view that is already freed.
  *Reproduced on GOG* with a build that starts the job 300 ms late and waits 600 ms between the two steps (calls at 0x4B7ED5 and 0x4AE1FD): the same address, call, and registers as in the dump. With only one of the two delays the game closed normally.
  The culling code is the same in the Steam exe; its cleanup was not compared, and nothing was run there. Not fixed: it is rare and only happens while the game closes.
  *Idea for a fix, not built:* at the call 0x4B7ED5, which ran only once in each test run, when the game closed: take the view off the list, wait about 50 ms for a job that has begun, then free it. To check before: whether the job copes with a list that
  becomes empty while it reads it, and whether views are removed during play too. No hook in the job itself, it runs every frame, in the main game too.

## Checked, no gap found

The four graph addons, texts, subtitles, missions and loading, energize and rebound plates, spawn events, story progress 4 (only the talk prompt), graph gameplay start.
AIDataDifficultySettingsAddon is 1 everywhere, so it has no effect. WorldMetaData and WorldContentElement2 look like content-menu data only.
A short web search (reviews, achievement lists) named no feature that is missing here.

# Second search, 2026-12-24 (after gaps 1-8 were closed)

Static reading again: nothing was run, built or changed, and the 360 was not watched. Player effects are inferred unless they say otherwise. "Checked" = the
claim was read a second time in the code or data. Sections 1-9 above are the first search.

| # | Gap | What a player would notice | Sure? |
|---|---|---|---|
| A | ~~Chimney traps move without easing~~ | **Done** (`traps.cpp`) | - |
| B | ~~Enemies wait while the Prince is hurt~~ | **Done** (`duelevents.cpp`) | - |
| C | ~~Six more values of DLCGameplaySettingsAddon~~ | **Done** (`settings.cpp`) | - |
| D | ~~King's weak state per level~~ | **Done** (`duelevents.cpp`) | - |
| E | ~~Hunter does not back off when his shape-shift is due~~ | **Done** (`shapeshift.cpp`) | - |
| F | ~~Epilogue's own voice lines 3 dB too quiet~~ | **Done** (`audio.py`) | - |
| G | ~~Data left big-endian in 6 objects~~ | **Done** (`convert_handlers.py`) | - |
| H | ~~Scripted lines do not count as "someone is talking"~~ | **Done** (`graphs.cpp`) | - |
| I | ~~Loading picture and title~~ | **Done** (`bonus.cpp`) | - |
| J | Prince's guard variants of the charge stop; Elika's 6 shape-shift reaction pairs | cosmetic | low |

## A. Trap motion (ProgressionModifier 6350f02c)
TU 823BBAD0 -> 82388550 computes position from a clock with an acceleration / constant / braking profile, for once (0), back and forth (1) and loop (2). Disc 82399840
/ 823664F8 and PC 0x8E9600 / 0x8E9530 ease only in mode 1, frame by frame; mode 2 is linear and its clock restarts at every loop.
153 DLC entities use type 4 (time) and all ask for easing: 108 in mode 1, 45 in mode 2 (STK04_TRP_Tremor_*, DLC_04_STK_Chimney_LU).
Fields: +0x18 duration, +0x1c top speed, +0x20 length of the acceleration, +0x24 its share, +0x28 acceleration, +0x2c mode. Related: 8234E958, 8234E6D0.

**Done 2026-12-24 (`traps.cpp`).** Position from the clock with the TU's profile for modes 1 and 2. Seen in the log at two Chimney traps (GOG): back and forth, 8 m in
10 s, and looping, 9 m in 2 s over many loops, both with 1 m of easing at each end. Nobody has compared the traps with the 360 on screen yet.

**Completed 2026-12-25: wall blobs were missing** (seen by hand after loading a save: some of the moving black blobs in the corridor of area 02 were not there). The
port had only half of the change. The blobs (`BhvTremor`) rest until the blob before them wakes them (see the recheck below).
* The TU restarts the mover's clock when a blob is switched on or off: new functions 0x827E5790 and 0x827E5818 (-> 0x8234E860), in the table 0x8205E8C4 of its state
  machine; PC table 0xD68730, entries 1 and 3. Without it a blob starts in the middle of its way and wakes the next one up to a round (12 s) late.
* On PC the clock goes on for 2-3 s of loading in which no mover is updated; on the 360 there is no such gap in a new game (loading a save was not looked at there).
  Movers that have not moved yet now start when the gap ends.

Checked: pictures of the corridor on GOG with that save, before and after. Start of the blobs in a new game, seconds after loading, 360 (recompiled) / PC: 3.8/3.8,
4.4/4.3, 5.5/5.3, 6.2/5.9, 11.3/10.9, 14.7/14.0, 18.1/17.2. The second chain (paths E331Dxxx) started 7 s earlier on PC than on the 360: chance, not a fault, see the recheck.

**Recheck, 2026-12-26 (row 1).** One fault fixed (last point).
* **What uses this motion:** all 153 movers of type 4 with easing are wall blobs, also those of the Chimney; no geyser or other trap. 9 cameras have type 4 too (once, no easing), type 5 does not occur.
* **What else in the TU touches the clock** (read only): the setters, the reset and the state machine of the blobs are the same on PC; the code for pausing was not compared. Different are the "finished" test (TU 0x8234E6D0; its two callers are not
  blobs) and type 5 (0x823BBB48); nothing in the Epilogue needs them.
* **How a blob is woken:** its `TremorSyncData` name the next blob, a place on its own way (0 to 1) and a delay. TU 0x828135E0 (PC 0x7BBD66, same values) sends the event if the position is within 0.01 of the place in an
  update; blobs out of sight are updated every 4th frame only (0x82821F78).
* **The 7 s:** two links of that chain have the place 0.5, where a blob is fastest. A hidden blob moves 0.028 per update at 30 frames/s, 0.014 at 60, the window is 0.02 wide: at 30 frames/s it can be missed and
  is then hit on the way back, half a round later. Seen in the log of three runs of the recompiled game: missed twice, hit once, and then its times are those of the PC (8.6 / 8.5 s, 20.3 / 20.2 s).
* **All groups:** the start of each blob compared with the time that the 360's data gives (start of the one before + way + delay). PC (GOG, log): new game 39 links, saves
  in areas 5 and 10 47 and 6 links, all within 0.10 s. 360: 67 links in two runs within 0.19 s except the two above. The blobs were not compared on screen.
* **Pause:** the clock goes on, but the engine moves the start of every blob by the length of the pause (10.40 s in the log); they go on where they stopped.
* **Loaded save, fault fixed:** some areas update their blobs for the first time up to 0.8 s later than others after loading. The old code gave all of them one start, so the first blob of a chain had already left its
  place and the next came a whole round late: 30 of 47 links in the Chimney, Hammam and area 06, by 2 to 20 s. Now each blob starts at its own first update; same save again: all 47 within 0.10 s.
  The 360 with a loaded save was not run (no save for it); in a new game its blobs move from the frame after their creation.

## B. Attack on a hurt Prince
TU 826CDEE0 skips the test "state 9 (hurt)" when manager +0xba2 (DLC) is set; disc 8269ADF8 and PC 0x7C89E0 (`DuelMgr_PrinceAttackable`) always test. `clash.cpp` calls the PC function too.

**Done 2026-12-24 (`duelevents.cpp`, `AttackableHook`).** Seen in the log of the King fight on GOG: the test is passed over while the Prince is hurt.

## C. DLCGameplaySettingsAddon dec10069: values with a reader (section 6 said there is none)
| Addon | Settings | Main -> Epilogue | Read by (TU; PC) | Effect |
|---|---|---|---|---|
| +0x08, +0x10, +0x14 | +8, +0x20, +0x24 | 480 s, 4, 8 -> 0 = off | 826CE1B8; 0x7CD080 | lowers the fight's level by 1 per step, not below 1 |
| +0x1c | +0x94 | 6 s -> 0 | 826CD7F0; 0x82CF40 | wait before Elika may be fetched |
| +0x2c | +0x50 | 5 s -> 3 s | 8279DFA0; 0x75D6A6 | wait before a knocked-down Elika can be helped |
| +0x18 | +0x3c | 0 -> 0.1 | 827206F0; 0x802B8F | a time in the complex attacks' slow motion |

No gap: +0x30 (1 in 6 -> 1 in 2, 826F1A08) is only rolled in event 0xd, on the path the Epilogue skips (written as well since the recheck of row 9); the id list +0x20 is the same as the main game's. No reader found for +0xec.

**Done 2026-12-24 (`settings.cpp`, `SettingsTick`):** the values are written into the settings object while the Epilogue is the selected game and put back when the player
switches to the main game. Seen in the log (GOG): all six change as in the table; the eighth value, +0x4c (60), is the same in both.

## D. King's WeakStateData
Reader: TU 826FF930 (disc 826CFF20, PC 0x7F0B90): list = goal data +0x60 + 0x34 * level + 0x2c, instead of the native +0x64. Level 4 has no entry (factor 1).
Struggle factor .4 / .75 / 1 at levels 1-3. Arena 1's flag f5 blocks the weak state; it was never seen in a log.

**Done 2026-12-24 (`duelevents.cpp`, `WeakHook`).** Tested by calling the function by hand in the King fight (GOG): level 0-4 give damage x100 / x175 / x90 / x45 / x1,
struggle x1 / .4 / .75 / 1 / 1. It was still not seen to start by itself. In the game the King has subtype 0x12, not 0xd.

## E. Hunter's distance
TU 826F1D68 (disc 826C24C0, PC 0x7E3D20): with goal data +0x60, manager +0xba4 and the timer +0x798 run out, "mode 2" distance (15 m at levels 1-3) whatever the attitude.

**Done 2026-12-24 (`shapeshift.cpp`, `DistanceHook`).** Seen in the log (GOG, area 3, with the timer cut to 6 s and the distance asked for by hand): 15 m while the change is
due, the attitude's distance otherwise. In play the game asks for the distance only now and then, so he does not step back each time.

## F. Voice level
Sound header +0x3c (16.16, looks like dB) is 3 higher on PC in 1,223 of 1,398 base voice lines per language; the recordings are equally loud (median difference
< 0.1 dB, 80 sounds decoded). 738 sounds that only the DLC has keep the 360 value. Not known: the rule for which sounds PC raised.

**Done 2026-12-24 (`audio.py`, `pc_level_raise`).** The differences in all 38,784 sounds that both versions have are whole dB (3, 6, 1, 2), so the field is a level. No header field says
which sounds PC raised, but the groups do: voice with +0x98 = 0 has +3 in 5,620 of 5,678 (99 %), and 632 of the 666 new voice lines are of that kind. The rule raises 3,292
headers (all languages). Left alone because the base game is mixed there: 14 new voice lines with +0x98 = 7, and most new effects.

## G. Unswapped data
* Mesh: ACT_King_Cor_body 787b4189, GFX_Ground_Rock_Explosion 9debeab8, GFX_TreeExplosion 53ba40e1: draw groups in the tail. `convert.py` runs
  `split_compiled_meshes` only from 4096 left bytes on; the small rest is not all junk.
* CompiledMeshInstance: OB6_GOO 2c524a8b (`U16_BLOB_OBJECTS` is the wrong rule, it must be a 32-bit swap), Prince_Sword 1e6bc1cd and footprints 8b6e32d0 (these two not checked twice).
  The user found the goo right on screen, so this may hardly show.

**Done 2026-12-24 (`convert_split_blobs`).** All Mesh and CompiledMeshInstance blobs go through one rule now, whatever their size; `U16_BLOB_OBJECTS` is gone. The draw groups of
9debeab8 and 53ba40e1 equal their PC twins. The King's body has no PC twin with the same mesh, so its groups are only plausible (base vertex 2453). The Epilogue loads and runs
with the new data (Chimney, area 3); the six objects were not compared on screen.

## H. Dialogue category
PlayVocalizationExecution2 +0x88 = 1 queues the line in category 4 (TU 825FE950). 8280E6C0 never lists category 0, which PC uses. 10 executions; 9 of 22 IsConvPlayingCondition count category 4.

**Done 2026-12-24 (`graphs.cpp`, `LineStart`).** Correction: PC did not use category 0. Its parent class sends the line as an event and the listener (0x7C6100) files it under category 5. The
port now puts the line into the queue itself, as the TU does, in category 4. The ten lines are the calls at the sprint attack (5), the shape-shift (4) and the Hunter's escape (1).

## I. Loading screen
TU 826775F8 / 8265F710 with DLC content: PreviewGeneric_MapSpec, title = the content's name. PC 0x6E80F0 gives PreviewIntoStorm_MapSpec without a code.

**Done 2026-12-24 (`bonus.cpp`, `LoadingSetupHook`).** Confirmed in the code: with the Epilogue selected the TU shows PreviewGeneric and the content's name for a new game and for a save. The title
for a new game was already right (`loc.cpp`). Both ways seen on screen (GOG).

## J. Low
ChargeAction DuelActions 4-7, 10, 11 and floats +712 (827FCE98, 827EDDB0, 827EDCB8). AnimPairs of b6d04080 into AnimSet 3c3c22e3 (826C0780): the DLC forge's copy
has them, the main game's copies (DataPC_lod) do not; which one is live was not checked.

## No gap after a second look
Missing objects, dangling references, shaders, textures, the 1,196 left-out streams, languages; hint DLC_TUT_MK_WEAK (nothing refers to it, probably cut); game state 0x141
(no DLC data tests it); byte manager +0x70f (enemy valid, covered by `shapeshift.cpp`).

## Coverage
836 of the 1,462 "new" functions have a disc twin with the same code. About 1,080 others (new and modified) below 0x82840000 differ; all were compared with their twin by script and the
differences looked at, partly shortened; only a part was read in full. Not decoded: 827C9608, 827741A8, 826D2598, 826D50E0, 8280F828, 8277EAB8. Not looked at: 0x82840000
and up (sound, renderer, physics, system libraries). Not compared: enum values in about 56 classes of variable layout. Vector code is mostly not decoded.

# Third search, 2026-12-25

Static reading plus old test logs: nothing was run, built or changed. It covered what the first two could not see: changed constants, functions without pdata, the code from
0x82840000 up, the converted data, and whether the ported parts match the TU. "Confirmed" = the difference was read twice in code or data. Player effects are inferred.

| # | Gap | What a player would notice | Difference | Effect | Size |
|---|---|---|---|---|---|
| K | A lost clash hurts the Prince | health loss and a hurt reaction after each lost clash | confirmed | likely, old logs fit | small |
| L | The Prince may charge through obstacles | he runs against a pillar, up to our 12 s give-up | confirmed | likely | tiny |
| M | Free place for the Prince at the clash contact | he may jump some metres near a wall | confirmed | unsure | small |
| N | "All light seeds" flag with the DLC installed | two more skins in the menu | confirmed | skins read once only | tiny; **user decides** |
| O | Enemy life bar during a shape-shift | bar flickers or shows the newcomer's health | confirmed | unsure | small |
| P | Next enemy is not flagged at the spawner | the newcomer may be seen before he is placed | confirmed | unsure | tiny |
| Q | Distance curve of 12 sound events lost | pillars and doors do not fade with distance | confirmed | unsure | small, converter |
| R | Wall scan around the Prince | unknown | confirmed | unknown | small |
| S | Low: see below | probably nothing | mixed | low | tiny each |

**K.** Clash attacks (bf42dcd9..df, ea3b0089) have damage type 0x11, damage 1. TU 82789D98 -> 8277D290 returns for 0x11 (8277D3E0): no damage, no event 0xf. PC 0x74C350 knows types up to
0x10; 0x11 takes the default path and ends as a normal hit (0x73EE60, 0x73ED20). Logs arena2 and a3b (out/pctest): event 15, "the enemy won", Prince state 9 (hurt). Not logged: that the damage event
(+0x14 = 1, +0x18 = type) really carries 0x11; log it first. The TU also stores the type at +0x900.

**L.** TU 827C1968 (827C1CFC-827C1D5C) sends a ray (826EAB00) and gives up the charge if it hits. `clash.cpp` uses `Blocked` only for the enemy's charge, not in `PrinceWants`.

**M.** On event 0x3b, TU 8277C3F0 calls 826EB7E8 and 826EDED8; attack type 6 (clash) gets a flag: 1.25 * R in 8 directions, the pack's extra distance (6.2 / 7.2 m) only in direction 0.
PC 0x733EC8 -> 0x7DEF80, 0x7E08F0 has no flag and adds the extra distance in all 5 directions it tries. The vector code is only partly decoded: log the Prince's position around 0x733F10 near a wall first.

**N.** TU 82687F00 registers 826659D8, which calls 8265B8B8(1) when the content list is not empty. PC has the flag (setter 0x6C9C20, getter 0x6C9C70) but no such trigger. It is said to unlock skins
aa308000 and ae5a8004 (check at 0x6CA7E0, not read twice). It is saved and changes the main game.

**O.** TU 826D50E0 asks 827E5A20 (a new enemy is on the way) and then keeps the bar. Disc 826A6998, PC 0x7D1380 do not.

**P.** TU 82731950 (82731A44) sets spawner +0x8c when +0xba4 (shape-shift arena) is set; 826283D0 uses it at the spawn. `DuelNextEnemy` (`duel.cpp`) leaves it out. Check the PC offset first.

**Q.** `audio.use_pc_originals` takes PC's whole BAO, so event +0x44 stays -1 where the DLC names a roll-off BAO. Events 0046a57a/578/57b/57d/57e/57f/580, 0046a4dc, 0045fed8, 004778e4/5/6. The curve
objects are shipped, only unused. Lost the same way, meaning unknown: +0x60 of 0046b308; header +0xc0 of 0047585b/5c/64 and 00477547.

**R.** The scan for walls and ledges in 8 directions (fighter +0x30): for the Prince, PC 0x822070 (disc 8270B730) skips directions 1 and 7, TU 8273BFB0 scans all. Its range (+0x38) is 10 m in the TU
(8275A920), 8 m on PC (0x7287A0). The one reader traced (0x7D6EB0) only asks for a body radius, so the range does not matter there.

**S.** After a clash the TU does not start the phase timer (8272CB10, 82743344; PC goal +0x639, 0x7EFA90). The immune enemy also ignores damage type 0x10 "Breakable" (82713400; `IsImmuneHook`). Duel Stop
clears +0xba2..+0xba9 (82730790; our `g_flags` stay). The enemy ignores type 0x11 (82713308; no sender found). Mesh trailer 4, 7776 is not turned into 4, 32 (convert_handlers looks for 1, 7776; no reader found).
The enemy can go from a complex attack straight to the next (826D2598); `EnemyWon` waits for its end.

**J, still open:** the DLC does fill the guard variants, but they are practically unreachable. AnimPairs: if the main game's copy of AnimSet 3c3c22e3 is the live one, Elika plays the Prince's animations in a
shape-shift. Check while the game runs: count at +0x10 of the loaded object.

## No gap found in the third search
Engine code from 0x82840000 up (sorted by script, only outliers read); reflected fields of grown classes; the values of the 49 absent classes; clash cameras (PC 0x802946 takes the type from the data);
big-endian rest in other classes; textures; traps.cpp, energize.cpp, hints.cpp against the TU.

## Coverage of the third search
Not compared with the TU: effects.cpp, actions.cpp, credits.cpp, settings.cpp (against the notes only). Not finished: 826584E0. Vector code is mostly not decoded. Constants were compared by script for all
functions of equal shape; struct sizes and offsets were left out as noise. Whatever is left is probably small, but static reading cannot rule it out; only a comparison with the 360 on screen would.

# Third search: what was ported (2026-12-25)

Tested on GOG only (new game -> King; saved game in area 3 -> Warrior, shape-shift), with the data of `out/pc_new3`. All runs ended with a normal quit, exit code 0. Not tested on Steam (every new
signature matches exactly once in both builds). `tools/scenarios/king_fight.sh`: the King without a saved game; the fight stops at the sprint tip, which waits for a key.

| # | Where | State |
|---|---|---|
| K | `duelevents.cpp` PrinceDamageHook | **Seen in the log:** the event has damage type 0x11; no event 15 (hurt) after a lost clash any more |
| L | `clash.cpp` Blocked(m, true) | A free charge still works (3 of 3); the refusal itself (something in between) not seen |
| M | `walls.cpp` PushHook | Runs at each contact (room 1.68 + 7.19 for the Warrior, 0.81 + 6.19 for the King). An ordinary complex attack moved the Prince 0.66 m; no clash near a wall seen |
| N | `bonus.cpp` InstallSkins, unsealed.ini `[Extras] UnlockSkins`, off | Checked in the game by the user (2026-12-25). PC: unlocks all skins, not only the two (0x6CA7E0 is answered with yes); the flag in the save is left alone (the TU sets it) |
| O | `shapeshift.cpp` BarHook | Seen in the log at each of 3 changes |
| P | `duel.cpp` DuelNextEnemy, spawner +0x8c | PC offset is the same (0x6B2390). Newcomers visible in screenshots |
| Q | `audio.py` dlc_changes | 12 events name their curve, all four curve objects are shipped and linked; not listened to. +0x60 of 0046b308 too |
| R | `walls.cpp` WallsTick | On. Back to 8 m and 6 directions when the main game is selected (log). In one run the Prince lost two ledge struggles in area 3, fell and was saved by Elika; no older log of area 3 has that. Fits the wider scan, not proven |
| S | see below | |
| J | `actions.cpp` AddAnimPairs | **It was a real gap:** the live set had 1813 pairs and none of the six, and Elika's six animations were not even loaded. Now held and added, taken away again when the DLC world is left |

**S:** damage type 0x11 does not hurt the enemy, type 0x10 not the one that is immune by f5; the attack after a charge does not start the phase timer (`duelevents.cpp`); Stop clears the event flags
(`duel.cpp`); mesh trailer 4, 32 in all 2217 meshes (`convert_handlers.py`). None of the first three was seen happening in a test.

**Left:** (1) 826D2598: in the TU an enemy's clash attack (type 6) can end before its animation does, when a following action is waiting. PC has no such condition for complex attacks and its state machine
was not traced; the enemy's next chain comes a moment later. (2) ChargeAction's guard variants, practically unreachable. Not a gap after all:
sound header +0xc0 of 0047585b/5c/64 and 00477547 lies in the XMAWAVEFORMAT behind the 164-byte header, which PC does not have.

**Traps:** `dlc_changes` must stay with events. Applied to sound headers it also copied sample rates (22050 -> 32000) onto PC's own audio data. `pcsig.py --update` merged into a local cache that was older than the
header in git and dropped three signatures (crash at the first clash); it now stops with a message. `convert.py` does not write `EKShadersPC_dlc.bin` (tools/shaders.py does): copy it into a new output folder.

# Fourth search, 2026-12-25

Static reading and old logs; nothing was run, built or changed. New this time: a list of all code that depends on the DLC's state, the port's own code against the TU, the converted data object by object,
and a comparison by script of the changed functions no note names. **No gap found that a player is likely to notice.**

| # | Gap | What a player would notice | Difference | Size |
|---|---|---|---|---|
| T | A stunned enemy may be forced into another attack mode | hardly ever anything | confirmed on both sides; effect in play not seen | tiny |

**T.** TU 826FE108 (disc 826CE768, PC 0x7EF4D0): a forced mode change (goal +0x63b) is accepted at once, but in the TU not in state 0x19, the stun after a lost clash (slot 0x108, 8272A668); then the normal rules
decide. PC always accepts. Forced changes come from event 0x3e (sent by 825FDF30, which also counts the Prince's deaths) and at the start of a goal. Our stun is state 23 / kStunned.

**U was wrong.** TU 823A6C50 (sounds off when a tutorial message opens and pauses the game) had been paired with PC 0x8EC370, which runs when the message closes (0x7BC2B6, message flag +0x21 clear). Different functions, no gap shown.

**Done 2026-12-25:** T (`duelevents.cpp`, `MayChangeHook`; the refusal itself not seen in a run) and the first fault below (`ClashForgetFight`, `ShapeShiftForgetFight`; no restart with a reused address seen).
GOG: King, and area 3 with clash, stun, both changes of form and the Prince's rescue, all with a normal exit.

**Faults of the port (read, never seen):**
* `g_enemyAi` (clash.cpp), `g_newcomer` and `g_timer` (shapeshift.cpp) are kept by the enemy's address and not cleared when a fight stops. If a restarted fight gets the same address, the opening charge can be
  missing or the Hunter's change come early. Fix: clear them in `DuelForgetArena`.
* `NpcSpawnedHook` (duel.cpp) sets state 0 after a shape-shift's spawn even if the native code stopped the fight (state 1). `DuelNextEnemy` differs from TU 82731950 if the next NPC is there but refused or dead.
* With the DLC the TU counts deaths and play time apart (82653318, 82653378); the port adds them to the main game's (settings +0x33c, +0x340). The PC readers seen are two conditions of main-game achievements
  (0x6970D0, 0x6A2CF0). No effect known.

**826D2598** ("Left (1)" above): not a condition of complex attacks but the end of the state that plays an interaction's outcome (82720950, PC 0x8037E0, exit 0x7CFCE0). Our clash plays the contact in state 4, so a port
would have to build the enemy's chain at the result and end state 4 early. Logs: 1.9-2.4 s from contact to the next chain, the most that could be gained. Suggestion: leave it.

**Seen in the Steam logs of 2026-12-24, so no longer open:** the Epilogue's credits after the real ending (unsealed.4.log), successful deflects, the common soldier with pack b6d043c5 and his charge (unsealed.3.log).

**Data:** all 48,739 objects of the 9 forges are there; only sounds are replaced by PC versions, with equal lengths. The "left ... copied" bytes of convert.py are class ids left big-endian (PC has them little-endian); nothing
is known to read them. 104 main-game sounds per language that the DLC's copy of WorldSection01 names have no stream on PC, as in PC's own data. The Czech package has 851 of 871 strings on the 360 too.

**No gap:** all readers of the DLC flags and addons are ported, known, or for the Xbox only; f5 in 82712E90 is covered by `IsImmuneHook` (PC has three callers); state 0x11b and the second list of ObjectBehavior (+0x38) are not new behaviour.

**Coverage:** of 1,744 changed or new functions that no note names, 740 were noise. Of the 944 others that were not read, the script found no added logic in 544; 277 have some, whose added conditions were looked at
where the twin is certain (mostly "is the object loaded"); 123 have no certain twin and were hardly read. The script sees added calls and compares only: no changed constants (third search) and no vector code.

# Fifth search, 2026-12-25

Static reading, DLC data and old logs; nothing was run, built or changed. New this time: the changed functions the fourth search had only sorted by script, the vector code (readable in `generated/default`, the
TU as C++ with the PPC instructions as comments), the port's code of 24-25 December against the TU, and the files outside the forges. **One fault of the port found (V), one difference of unknown reach (W).**

| # | Gap | What a player would notice | Difference | Size |
|---|---|---|---|---|
| V | Clash next to a slanted wall: the Prince is pushed sideways | he may be set down metres beside the line to the enemy | confirmed (read by three agents and once more) | about 6 lines |
| W | Hits that were moved to a zone: the TU measures from the original point | unknown, a small shift at most | read by three agents | small to medium |

**V.** `walls.cpp` PushHook, the second probe (`probe(dir, radius + next.extra)`, direction 0, clash only) uses the formula of the first: along the wall's normal. TU 826EDED8 (826EE114-826EE238) does not use the
normal there: `d = at - hit.pos; missing = (radius + extra) - |d| - |dot(d, push)|` (d not normalised in the dot product), and if missing > 0.0005 `push += d / |d| * missing`: straight back. Same result at a wall
faced squarely. Calculated for room 1.68 + 7.19, wall 5 m ahead: at 30 degrees TU 3.9 m back, port 4.5 m, 2.3 of them sideways; at 45 degrees 5.3 m, 3.8 sideways. Never seen in a log (two pushes, about 0.9 m along one axis).

**V done 2026-12-25 (`walls.cpp`), seen in the log** (GOG, area 3): edge 5.43 m ahead at 44 degrees: moved by (2.48 2.40), straight back; the old formula gives 4.98 m along the normal. Squarely: 4.73 m back.
Recipe: `tools/scenarios/from_save.sh` with `UNSEALED_TEST_CLASH=pppppppppppp UNSEALED_TEST_LEDGE="-80.5,-73,0.05,6,-79,7,4"` (the 7th value is new: the Prince's sideways offset). The probe (0x7D7D00) reads the stored scan, not a new ray:
after a long sprint its points are where he started, and right after a test's teleport they still follow his old facing.

**W.** TU hit records have the original point and normal at +0x40 / +0x50 (8273BB28), before 82733C10 (PC 0x818420) moves the hit to a zone of the entity at fighter interface +0x810 and sets +0x34 (`Hit::moved`, called `edge` before, which has
nothing to do with edges). 826EDED8 uses the originals then; the PC record has no room for them. Each hit is logged now ("walls: direction ..., moved 0/1"). **It does
happen:** 1 of 7 hits in area 10 (13.2 m away, so without effect), none of 55 in area 3 and of 8 in area 8. Area 5: no clash within the test's time; the King's hall: no hit. Not ported; no case with an effect seen.

**The two open faults of the fourth search cannot happen in play** as far as traced: `NpcSpawnedHook` (a refusal needs arena +0x53, which `DuelNextEnemy` clears; 39 of 39 logged spawns fine) and `DuelNextEnemy` with an NPC
already there (39 of 39 logged: none). A smaller one, never seen: with f1, if another spawner's NPC reports first, state 1 may stay instead of 4.

**No gap:**
* 823A2E60 (disc 82380B10) lost a timer for ProgressionModifier type 5: all 201 of them in the DLC are type 4 (153 entities, 9 cameras) or 0 (39 cameras).
* Vector code: 827C9608 = disc 8270E6C8, 827741A8 = disc 827171D0 (both "not decoded" before), 827738C0 = disc 826D2B90, 827C8E30, 82772FF8, 8273BB28 and the rest of 57 functions. `clash.cpp` Blocked, EnemyCharge and HoldBody match.
* Port against the TU: settings, effects, credits, actions, traps, graphs, duelevents, the rest of walls, the changed parts of shapeshift, clash, duel and bonus.
* 23 enemy states 8272B1F0-8272FA40 (only a field for the previous state), jump tables of 398 pairs, 16 duel functions left from a comparison of 2,957 pairs by script.
* Data: music type numbers, 14 "MISSING" shaders at the start (in no 360 cache either), enum values in 60 classes, all warnings in the Steam logs. DLC package = 9 forges, shader cache, spa.bin; the TU has only executables.
* 82647718 returns 0 for language 11 (Korean): not an Epilogue feature.

**Not settled, low:** the 19th entry in the handle table of 82642F00 (a menu class); AudioEvent type 19 and SpeechEvent type 27 (reader not found, no changed one seen).

**Coverage:** below 0x826C0000 about 170 functions without a twin were judged only by callers, callees and strings (they look like loading, containers, Xbox), and about 290 small ones, constructors and menu handlers only by
script. Above it about 30 tiny ones. Not covered: vector code from 0x82840000 up; the PC side of some data questions (taken to equal the disc). struggle, energize and hints were only checked in part.

## "Some quick-time events feel too quick" (user, 2026-12-25): checked, no fault found
Static comparison with the TU plus the user's logs; nobody watched a 360.
* Slow motion of a complex attack (TU 827206F0, PC 0x802A40): same code. The attack's own speed (DuelComplexAttackData +0x28) counts unless it is -1, then the
  difficulty row's +0 (+4 for type 5). Our rows equal the 360 data.
* **The Epilogue is quicker by design:** level 1 runs at 0.40 instead of the main game's 0.25, level 2 at 0.40 instead of 0.35, level 3 at 0.45 instead of 0.40.
  Own speeds: Hunter's clash attack bf42dcda 0.8, bf42d561 1 (no slow motion), Warrior bf42c31c and bf42c3a8 1, King bf42c6dd 0.5. The main game has such attacks too (36 of 174).
* Deflect prompt: slow motion 0.4 / 0 / 1.0 / 0.5 as in TU 8272D458. In the user's logs it is on screen for about 1.2 s, 0.8 s for some of those after a hit; 8 successes, 6 failures.
* Sprint clash prompt: tap at least every 0.25 s, as in the TU.
* `python tools/research/duel_attacks.py dlc` lists the attacks of the DLC data, `... main` those of the main game.

# Recheck of the fights, 2026-12-25 (rows 2 to 5)

All TU functions that touch the same fields and events were listed, and the state machine of the fighters (TU 82748170, disc 8271A4E8) and the event handler (82742D28, disc 82713190) compared completely.
Runs on GOG in area 3 (Warrior and Hunter), area 8 and the King's first fight, nobody at the keys, all with exit code 0. Nothing on Steam except old logs; no address was added.

* **Can the Prince be hit without a way out? No** (row 2). The ways out of the hurt state are the same in the TU, the disc and on PC. Log of 40 s in area 3 without any input: he is free for 2.7 s or more before
  each hit. Shorter only in the enemy's
  chain after a clash he won (0.1 to 0.9 s between its 2 or 3 attacks), and once a throw (state 19) followed a hurt state directly; 3.8 s free after it.
* **Stun:** the TU's state 0x19 accepts only message 7 besides its parent's, our state 23 also those of the normal stance (heavy hit, evade, attacks). Read only, left as it is.
* **King's weak state** (row 3): it does start by itself. A play-through of the user (Steam, level 1) has it 7 times, damage x175, struggle x0.4. That arena 1's f5 blocks it is still read only.
* **Changes of form** (row 4): Warrior -> Hunter -> (the Prince falls and is saved) -> Warrior -> Hunter in one fight: fine, health and bar kept.
  **Fault, fixed (`shapeshift.cpp`, TimedShift):** a change that is due when the enemy loses a clash began in the one frame between the attack and the stun, and the stun was lost. In the TU the outcome (0x1A18) goes
  straight to the stun. Seen only with the test's timer: in play the Prince must be 8 m away, after a clash he was 2.5 to 4 m away. Same run after the fix: the stun plays (1.4 s), then the change starts.
* **Blocked charge, L** (row 5): the refusal is seen now. `from_save.sh`, area 8 (`TELE=@9a580a98`), `UNSEALED_TEST_CLASH=p UNSEALED_TEST_LEDGE="665,108,0.01,0.5,700,0,10"` puts a wall between the two.
* **Wall scan, R, and the two lost ledge struggles:** not the cause, by the code. Whether a hit throws the Prince (PC 0x813550, 0x803073, 0x813C50, 0x7E07B0; probe 0x7D7D00) depends on direction 4 only, within his body
  radius. R added directions 1 and 7 and the range beyond 8 m; of the five callers only our push at the contact looks at other directions. A test without key presses loses every struggle.
* **Start of an interaction:** the TU (82720520, disc 826EE8D8, PC 0x8028C0) also sets the new action back to its start (822BB5E8, PC 0xA57C40). No note had it. Tried on PC with a hook: all 13 interactions seen
  were at 0.00 s already, so it was not ported.

For tests: `from_save.sh` loads the newest save in `SAVES`. An autosave made after a won fight must not be in that folder, or no fight starts.

## Row 6: deflect prompt, state timer, Elika on foot

* **Deflect:** conditions, prompt and slow motion are the same in TU 8272D458 / 827434F8 and `duelevents.cpp`. GOG, area 3, with real key presses: prompt, the Prince deflects (event 0x40), prompt gone as a success, the
  fight goes on; pictures show the prompt during the slow motion and none afterwards. Failed ones end with event 0x27. Run: `UNSEALED_TEST_DEFLECT=1` (counts the Prince as guarding), `--combo` with one key after the
  other; `pctest.py` prints when it changes the key.
* **Not explained:** two prompts in the user's Steam logs (unsealed.6.log 6087718, unsealed.7.log 7600187) have no line about their end. The game hides a prompt by itself at some events, which was not logged; now it is
  ("hidden by the game"). In all test logs every prompt has an end.
* **State timer:** TU 826FE710 leaves out only the timer +0x660 while an interaction is pending or active, not +0x640; so does `StepHook`. Read only.
* **Elika on foot** (82732C90): same condition, only where she is fetched because of the 8 m. In the log of 7 fights with the King (18.5 m away), one of them the user's.

## Row 7: rules switched on again, line queue

* **Fault, fixed (`graphs.cpp`): the Epilogue's rule books came back late after a world reset** (load, new game, quit to the menu). The TU's world component adds them at the start of every frame if they are not
  in (82197920 -> 82189DC8); we looked only every 16th time, and 5 frames without them were seen after a load. No rule of the main game was seen to start in that gap, so what a player would have noticed is not
  known. Now they are added at the same place in the frame as in the TU: in the log in the same millisecond as the reset.
* **Taking the books out** (switch to the main game) left out that the TU first stops the rules that run (8244BDD8). It did no harm only because the world reset of the switch mostly came first. Now the engine's own function
  does it (PC 0x9BD8A0). That it finds rules still running was not seen: in the runs the reset had always stopped them before.
* **Rules after a load:** a save made in the Epilogue holds the main game's rules as "off", and after a load they stay off when the Epilogue's rule ends. The TU does the same, by the code: the reset applies the
  save (8235CFB8, PC 0x8B3780) after resetting the graphs and before the books are back. The next reset switches them all on, so nothing gets into the main game.
* Rule 32c24007 (tutorial) starts and is switched off again in the first graph update of a visit. That is the order inside the engine, not a delay of ours.
* **Line queue:** arguments, line id (+0x6C), category and the readers (8280E6C0, talk prompt 826215B0) are the same as in the TU. Only the ten `PlayVocalizationExecution2` of the DLC use our function, the main game
  has none. Read only, except for the line of the sprint attack, which is in the log of the King's fight.
* Runs, all with exit code 0: GOG: King's first fight; new game, quit, new game again, quit, switch to the main game (up to its Load page); a save loaded, quit, loaded again. Steam: a save loaded; the call that takes the books out ran on GOG only.
* Not covered: the area conversations (ODD rules) were not played through; whether one repeats after a load is not known. Their tags are in the save.

## Row 8: Elika's six animations, duel packs, action blocks

* **Fault, fixed (`engine.cpp` ReleaseLoaded): what the loader held of the Epilogue was never given back.** A handle has two counters: +8 keeps its object loaded, +4 only the handle. `LoadedObj_GetHandleById`
  raises +8, but we released with 0x745430, which lowers +4. The action blocks, duel packs, Elika's animations, rule books, settings and credits addons, the Energize effects and the missions were affected.
  The counterpart is 0x5104A0 when +8 reaches 0 (as after SetMission, 0x406F0F). The handles were also taken again at once, which would have kept the objects; now that happens just before the DLC world loads.
  No effect on play is known, only memory: the action ids of the five blocks are in no other `ActionBlock` of the main game or the DLC. Seen in the log, GOG and Steam: all loaded in the Epilogue, none left
  after the switch; before the fix Elika's animation stayed. The Energize effects (Hammam, GOG): gone after quitting, there again after the next load.
* **TU:** each addon is applied to its characters when they appear (826C0780, slot +0x44) and undone when they go (826C43F0, slot +0x48, called from +0x40): original pack back, blocks and pairs out. No note had the undo.
* **Animation pairs:** seen in play (pictures, area 3): during a change of form Elika crouches in her own pose, not the Prince's. The set 3c3c22e3 goes away with Elika when the player quits, so the main game gets a new
  one with 1813 pairs; `RemoveAnimPairs` had nothing to do in any run. We add the pairs at the first fight, the TU when Elika appears; the six belong to changes of form only.
* **Duel packs:** the entities of Hunter, Warrior and King in the DLC name their addon pack themselves. The Prince (4 skins) and the common soldier (4 kinds) name the main game's pack, and `SetupHook` replaces it at the
  start of a fight. That the types 8 and 0xf-0x11 are these four kinds is read only.
* **Other readers of the pack:** only 0x7DED20 and 0x7DEDE0 read it from the behaviour (condition 0x697440, all combos done). On PC they count the combos of the main game's pack, in the TU those of the addon.
  It belongs to an achievement; left as it is. The two counts were not compared.
* Runs with the fix, all with exit code 0: area 3 fight with a change of form, quit, main game's Load page (GOG and Steam); on GOG also back into the Epilogue and a second fight, where all is loaded and added again.
* A fight in the main game after an Epilogue visit was not played; a main game save was loaded after one (GOG).

## Row 9: settings and difficulty

* **Fault, fixed (`dlcworld.cpp` SelectGame): the number of fights won in the Epilogue got into a new main game.** The level of a fight is `4 * fights won / 16 + 1`, 4 at most (826CE1B8, PC 0x7CD080; settings +0x14
  and +0x18), unless its DuelArenaEvent names one (+0x18). A saved game sets the number, New game does not. Seen in the log on GOG: area 10 save (6 fights), quit, New game of the main game: still 6 in its opening, so
  its first fights without a level of their own would be at level 2 instead of 1 (by the formula, no such fight was played). Now the main game gets back the number it had before the switch: 0 in the same run.
* **The other way round it is left as it is:** a new Epilogue starts with the number of the main game played before in the same session. By the code the TU does the same: only 82704750 and 826CE1B8 use the number,
  it is not in the addon, and applying a save (8235CFB8) is the same as on the disc. Read only. It matters for the soldiers and the second part of the King's last fight; all other arenas of the Epilogue name their level (1 to 4).
* **Fields:** the TU's class table of the settings (0x82D6B5A8) names every field with an accessor that asks the addon: +0x08, +0x20, +0x24, +0x3C, +0x4C, +0x50, +0x70, +0x88, +0x94, and the rows. All are ported except
  the id list +0x70 (same content by section C, not compared again). New: +0x88 (addon +0x30), without effect as far as known. PC reads each field in the same functions as the TU, the rows in 9 calls on both sides.
* **Switching** (GOG): 9 of 9 values are the Epilogue's while it is selected; in the main game its own are back, also after loading a save there, and 9 of 9 again in the second visit. The settings object stays at
  the same address. Two of the nine are equal in both games. Read from memory by `UNSEALED_TEST_DUELLOG=1` ("test: settings").
* The TU sets the addon when the DLC world is loaded (82693698) and takes it out when it goes (826936A8); we do it at the switch. No fight can run in between.
* Deaths and play time (fourth search) still go into the main game's statistics, and into a new main game in the same way.
* Runs, all with exit code 0, GOG only (no address was added): two visits with a fight in each; Epilogue, then a main game save; Epilogue, then a new main game, before and after the fix. A main game fight was not played.

## Row 10: credits, loading picture, skins

No fault found. The two entries in the credits were added afterwards.

* **Credits after the ending:** seen on GOG (scene d9d6ca85 started by the test, area 11 save): the Epilogue's names for 68 s, then the menu by itself, exit code 0. A Steam log of a real play-through has the same
  (list, 71 s, menu, then a new game). PC marks the page only for this (+0x9c) and clears the mark when it closes (0x6C5242): Extras > Credits right after the ending starts with the main game's names (picture).
* **Functions:** the list is read only in 82671728 (PC 0x6E6630), the addon is asked for there and when the page opens (82681020). The page's second layout (TU +0x6a, PC +0x9e, clip +0x71), which
  `NextHook` leaves alone, is not used by the ending: its clip has +0x70 = 1, +0x71 = 0. Only `DE3C_Doors_A3_SCE_SE_FakeCredits` of the main game has it.
* The TU also adds an entry to the main game's list: ported 2026-12-26, see `differences.md`. Seen in Extras > Credits.
* **Loading picture:** while travelling (TU +0x111, PC +0x149) TU and PC both take PreviewGeneric for a place they do not know, so the hook rightly leaves that case alone. **Corrected 2026-12-26:** an earlier
  version of this note said that both games show the same picture. They do not: a new main game shows the Prince with his donkey ("Into The Storm", PreviewIntoStorm), also after the ending, the Epilogue the
  Prince with Elika (PreviewGeneric). Seen on GOG for new games.
* **Skins:** the answer of 0x6CA7E0 is used in three places, all in the skins menu (0x6D2562, 0x6D26DD, 0x6DF903). The flag is also set by 1001 light seeds, on PC as in the TU. That the TU unlocks the two
  prototypes by itself was missing in `differences.md`. `UnlockSkins=1` was seen on GOG with an empty
  profile: the three extra skins of the Prince and the three of Elika are locked without it and available with it, and Altair is worn in a new main game. The codes are in the profile, which is in the registry and not in the
  Documents folder: use `UNSEALED_TEST_PROFILE` for such tests.
* Runs, GOG only (no address was added), all with exit code 0: `from_save.sh` with `SCENE=8:d9d6ca85 SKIP=1500`; the same, then Extras > Credits and a new main game; a new main game alone.

## Row 11: converter, meshes and sounds

All converted objects were compared with their PC twins, and where they differ also the DLC's 360 object with the 360 main game's. What differs was changed by the DLC, is unused memory, or is a value that the
two platforms have different in the main game too; a few such bytes (cameras, two animations, one fight scene) keep the 360's value. Textures were not looked at again (compressed separately, `data_formats.md`).

* **Fault, fixed (`convert_handlers.py` vertex_ranges): the vertex range of draw groups in 11 meshes** (King's body, Hunter's skin and heart, falling rocks, tree, five of the DLC's own). The PC passes first vertex and
  count to `DrawIndexedPrimitive` (0x48DE30); the 360's first vertex is too low in some groups. PC's main game has the right one in all 135 such groups. Seen in the King's fight (GOG, logged at 0x48DE30): 2453
  before, 5106 and 5567 after, as in PC's own copy. Nobody has seen a wrong picture; D3D9 does not promise a right one. Five of the DLC's meshes also count too few vertices. The main game has no such case, so the
  larger count is what D3D9 asks for, not a value of the PC game.
* **Fault, fixed (`audio.py`): 9 sounds had the kind (+0x98) of another sound** with the same recording: levers in the Hammam, doors in areas 8 and 10, the change to and from the Hunter. What the field does is not known;
  recordings of a lever before and after show no clear difference.
* **Roll-off curves (Q):** the 12 events name curves that are shipped and linked, with sensible values (silent from 35 to 400 m). Read only, not listened to while walking away.
* **Voice level (F):** the rule was counted again over all pairs, same result. Read only.
* **Added sounds (7), found in recordings of the game's own output (GOG):** both whispers (test data in which the random container holds only these two), the lever sounds, 00477aa1, and 0045eeb6 in the cutscene
  c80350df: very quiet, but all four layers fit for 5 s at the same moment. Nobody has listened to them by ear.
* **All 3,376 converted sound headers:** data size, storage and length are right; the decoded data fits the decoded 360 sound. Those with a recording of the PC's main game differ slightly in length, as in the main game. Three
  new events (004779f1 to f3) name a curve that does not exist on the 360 either.
* The new data differ from the old in these 11 meshes and 9 sounds only. Six runs on GOG, all with exit code 0; nothing on Steam (the converted data are the same for both).

# Account for every new function of the title update, 2026-12-26

`data/tu_functions.tsv` has a line for each function of the TU that is new, modified or changed in more than addresses: where it is ported, whether the PC has the same, why it
is not needed or left out. No line is `unknown`. Written by `tools/research/tu_account.py`, which keeps the lines with `by` = hand and finds the rest by rules.

| Kind in `fdiff.json` | Functions | Same as on the disc | Ported | Not needed | Left out |
|---|---|---|---|---|---|
| new | 1,652 | 1,175 | 210 | 263 | 4 |
| modified | 802 | 626 | 92 | 82 | 2 |
| changed | 22,599 | 22,582 | 7 | 10 | - |
| leaf (without .pdata, new) | 72 | 29 | 28 | 15 | - |

* **How.** `tools/research/x360match.py` pairs the functions of both 360 images again, now with the addresses resolved (strings, constants, class ids, tables, functions). Two thirds of the
  "new" functions turned out to be disc functions that `fdiff.json` had not paired. What was left was read as a difference of pseudo-code, about 1,200 functions.
* **How sure.** Read only, except where the topic's note says otherwise. "Ported" = the source covers what the function is for, not that every instruction was compared. Weaker
  than the rest: the menus around the content package (8264-8267, replaced by `bonus.cpp`), the loader of the shader pack (8291xxxx) and the console's loading code, which were
  judged by their callers and calls.
* **One gap found, ported** (`shapeshift.cpp`, `Enter5Hook`): a fighter's turn to his opponent can be put off until his next state (+0x2d0). Most states make up for it when they
  start; state 5 (the enemy's complex attack) does so only in the TU (8272D388, PC 0x8134D0). Seen in the log
  (GOG, area 5, once in a fight of about 70 s at fivefold speed: "state 5 starts, with the turn that was put off"); the turn itself was not watched. On Steam only that the
  state is reached. The enemy could begin such an attack facing the wrong way before (inferred).
* **Looked like gaps, are none:**
  * second list of ActionBlocks in the characters' behaviours (822A8AF8, 822A8C78): filled by DLCBehaviorAddon, `actions.cpp` does it.
  * 82746F08 sets a new enemy up although the arena tells him to wait (TU +0x70e): `RemoveOld` clears PC's +0x259 for that.
  * 826710C8 switches the power itself as well: the event does that on the disc too, and `energize.cpp` calls both at the start.
  * 82821580 skips the text "Empty_String": the two ways on which the Epilogue has such texts check it before.
  * 8281EE50, 82820AB8 read the hint option from the gameplay manager instead of the settings: the menu writes both.
  * FuzzyZoneComponent has a new virtual (823E5D70): the Epilogue has no such object.
* **Left out:** deaths and play time counted apart (825FDF30, 82653318, 82653378), the end of an interaction's outcome (826D2598), the hit's original point (8273BB28, gap W), the
  skins at 1001 light seeds (8266AB80; setting `UnlockSkins` instead).
