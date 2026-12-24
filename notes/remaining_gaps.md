# Remaining gaps between the Xbox 360 Epilogue and the port

Research of 2026-12-24, at commit 855353b; gaps 1-7 were then ported the same day ("Done" lines). **The rest is static reading** (TU and PC code, DLC data, old logs) unless it says otherwise: no
game was started, nothing was built, and the 360 version was not watched. "Inferred" marks what a player would notice but nobody has seen.
Deliberate differences are in `differences.md`. TU = 360 title update (`out/x360/tu.pe`), disc = 360 disc build, whose code the PC exe matches.

## Overview, in suggested order of work

| # | Gap | What a player would notice | Sure about the code? |
|---|---|---|---|
| 1 | ~~Shape-shift smoke dies early~~ | **Done 2026-12-24** (`effects.cpp`) | - |
| 2 | ~~Epilogue credits not used~~ | **Ported** (`credits.cpp`); after the ending itself not seen yet | - |
| 3 | ~~Rules switched off are never switched on again~~ | **Done** (`graphs.cpp`, log) | - |
| 4 | ~~Enemy reaction to "opponent hurt"~~ | **Done** (`duelevents.cpp`) | - |
| 5 | ~~Deflect prompt with slow motion~~ | **Ported** (`duelevents.cpp`), prompt seen; a successful deflect not | - |
| 6 | ~~Epilogue difficulty table~~ | **Done** (`settings.cpp`, log) | - |
| 7 | ~~Two dialogue sounds~~ | **Converted**; not listened to yet | - |
| 8 | Smaller and unclear items | see below | mixed |
| 9 | Achievements | left out on purpose | - |

4, 5 and 6 change how the fights feel. The user's rule so far: match the original, no tuning of our own.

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

**Done 2026-12-24 (`src_pc/effects.cpp`), seen on screen.** Simpler than the plan below: our class's vtable slot +0x44 ("wants a target") answers no for
flagged operators, but only while 0x977ED0 runs. The flag is the byte that stays in the object's blob. Area 10 on GOG: the slot is empty for about 0.2 s, the
smoke lasts the whole 3.7 s of the entrance and then ends. `REPOP_TEST_SMOKEOFF=1` gives the old behaviour. Also run in areas 3, 5, 8 (GOG) and 10 (Steam).
The Hammam's effect (4a9f4000) now goes on without a target too.

**Hammam intro, seen on screen 2026-12-24 (GOG):** the Hunter lands, the smoke covers him, the Warrior stands there when it clears. The scene's animations last 16.33 s,
the FXClip starts at 15.5 s, the Warrior comes at 16.4 s and the effect then gets its target. The user saw the smoke 5.5 s too early: that was the fight picker, not the
game. It dropped the Prince into the arena from 1 m up, which counted as a deadly fall from the save's height; Elika's rescue made him and her start the scene 5.5 s late,
the engine set the Hunter back to match, and the FXClip kept its time. Two normal play-throughs (logs of 2026-12-21) have no such delay. Not the frame rate: animation,
game and real time run alike. For scripts: `REPOP_TEST_TELEPORT="5:-14.89,30.33,-136.10"`, not `5:@953a0001`. The picker's save is from before the three levers, so the corruption is not drained.

**First plan:** hook 0x977ED0 and repeat its loop, but do not count a missing target for flagged operators. Instance +0xac = array of 0x20-byte entries,
+0xb0 & 0x3fff = count, entry +4 = FXTargetEntity, its +0x14 = operator. Keep the function's last test (instance +0xc, when bit 4 of +0xb4 is set). The PC
operator is 0x24 bytes, so there is no room for the flag: remember flagged objects when they are read, or compare ids. Then take out `a[0x25b] = 0`.
**Test:** area 10 recipe in `differences.md`; the smoke must stay from "shift: loading" until the new enemy is there, and must then end (FX rule e3258b4f).

## 2. Epilogue credits

`DLCCreditsAddon` (e77f4b5e) lists four Credit objects: eaeb1861 (the "PRINCE OF PERSIA: EPILOGUE" team), e77f4b64 (testers), eaeb186f (voice talent),
0d21c001 ("IN LOVING MEMORY OF FARAH", the donkey joke).
* TU 82681020 sets menu handler +0x101 when the addon exists; 82671728 then takes the list from addon+8 instead of CreditManager (`[82E08AD8]`+8).
* The ending `DLC_11_SCE_Final_Cin` (d9d6ca85) has a PopCreditsClip. `src_pc` has no credits code, so PC should show the main game's list. Look at it first.
* PC places to start: PreGameCreditsMenuHandler (99ff0169) used at 0x69BEFA, 0x6A0A25, 0x6C1521, 0x6C259A, 0x6C25EA, 0x6C6467, 0x6C64DE, 0x6CE7D4;
  CreditManager (4ee25132) at 0x83F9E1, 0x869CAF, 0x88EF44; PopCreditsClip (1883c49f) at 0x6C0271, 0x6D2E14, 0x6D4BE1.

**Ported 2026-12-24 (`credits.cpp`).** As read, the TU swaps the list on every credits page once the addon is loaded. We do it only for the page that the
ending's PopCreditsClip opens (it sets page +0x9c, 0x6C2590); Extras > Credits stays the main game's, on the user's wish. The list was seen on screen through
Extras (now `REPOP_TEST_CREDITS=1`), and Extras without the switch shows the main game's. The credits after the real ending were not run.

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
on GOG: prompt, slow motion, prompt gone (never pressed in time). That run used `REPOP_TEST_DEFLECT=1`, which counts the Prince as guarding. On Steam (area 10) the prompt also came without the switch.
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
* **King's WeakStateData** per level (100/1, 175/.4, 90/.75, 45/1, 0/1) in GoDuelDataAddon: no reader found.
* **Respawn of a dead enemy** on EnemySpawnEvent (`duel.cpp`, near the flags): not ported; only reachable in area 5 and probably never happens.
* Options menu: the TU nudges slider values by 0.005 (82647BA8, 82654320); negligible. Xbox presence text (82675368): not needed on PC.
* `duel.cpp` says "f[4] is not ported", but it is (see `clash.md`): old comment.

## 9. Left out on purpose

Achievements: 12 PopAchievement* conditions, graph addon e6128005, counters in DLCGamePlayAddon, DLCGameStageEvent. The stage event seems to serve only them.

* **Main-game bug, not ours:** closing the game during the opening cutscene crashes (0xC0000005, GOG 0040787b, OperatorBillboardViewPlane without a camera).
  A build from before these changes does it too. Not fixed.

## Checked, no gap found

The four graph addons, texts, subtitles, missions and loading, energize and rebound plates, spawn events, story progress 4 (only the talk prompt), graph gameplay start.
AIDataDifficultySettingsAddon is 1 everywhere, so it has no effect. WorldMetaData and WorldContentElement2 look like content-menu data only.
A short web search (reviews, achievement lists) named no feature that is missing here.

## Not tested by anyone yet

Other languages; GOG from start to end; a real completed main-game profile in the pop-up; a real autosave after switching games; the credits' way back to the
menu; the clash with common soldiers. There is also no packaging or README for other people.

## How far this goes

* The TU has 1,472 new and 781 changed functions of 64 bytes or more that no note or source file names; many are compiler noise or library code.
  Roughly 110 were read, the rest sorted by automatic comparison only. **More small gaps are likely**, most of all in the fights.
* Changed small functions without pdata are missing from `fdiff.json`, so this method cannot see them.
* Not read: 8272CB10, 8272C310, 827C9608, 827741A8, 827738C0, 826D50E0, 826CE1B8, 826EB7E8 (duel); 82606B38, 82605090, 824BE460, 82388550, 8262D388, 8266AD20,
  8265EC90, 82683F20, 82677B90, 822B6840, 822B3358 (other); BhvNPC and BhvGameItem changes.
* Tools: `x360lift.py ADDR`, `x360fdiff.py TU_ADDR`, `x360xref.py IMG ADDR`, `pcre.py`, `dlcspec.py`.
