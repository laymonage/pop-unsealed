# Epilogue tutorial hints and DLC UI strings

## What the title update (TU) does
* **Text.** The DLC hints are named `DLC_TUT_SPRINT`, `DLC_TUT_SPRINT_EXIT`, `DLC_TUT_MK_WEAK`, `DLC_TUT_MK_WEAK_EXIT`.
  The base tutorial table (`LocMagmaTutorials_MGB`, NameMap domain `0x9F36E49D`, key crc32(name)) has none of them, and the
  converted DLC forges carry none either (scanned every FILEDATA object of DLCWorld, DLCWorld_Ext, lod_dlc).
  The TU builds its own table in code: fn `0x824466C8` fills a map `{language, variant 0|2, LocStringId}` -> wstring
  (variant 2 = PS3 duplicate). `LocStringId` is a reflected enum (names + crc32 at `0x82D30860`, 24 entries: 0 DLCTitle ...
  5 DLCCollectedFrescoText, 9..12 the four hints, 13..23 `DLC_DIVISION_*`). Languages 1 en, 2 fr, 3 es, 5 de, 8 it, 9 ja,
  11 ko, 13 nl (same enum as the LocalizationPackage language). `tools/gen_dlc_strings.py` extracts it into
  `src_pc/dlcstrings.inc`.
* **Rule.** `DLCGraphAddon` objects (5) add a `GraphRuleBook` (+ variables) to an existing graph when the DLC world
  component activates (addon vtbl +0x38 = `0x821B0000` -> `Graph::AddRuleBook` `0x82444730`; +0x3C removes). Only 0xE2FD8089
  touches hints: rulebook 0xE2FD808A -> TutorialGraph 0x14A38039; rules `DLC_Sprint_Rule` (GenericRule: Boolean, FightArena,
  PopState conditions -> `TutorialExecution` with `TutorialMenuInfo{"DLC_TUT_SPRINT","DLC_TUT_SPRINT_EXIT"}`) and a
  `DLC_POP..._Disable_Rule`. The other four addons: 0xAB5D411F (DLC_Audio_Book, 3 inline variables, graph 0xDA22E3A4),
  0xC2DA006F (Voices_Graph rulebook, 2 variables), 0xD2B90002 (FX graph 0x6FAB4001), 0xE6128005 (DLCAchievementBook ->
  0x20BBC006). Not applied on PC: variables are inline objects of the opaque blob, achievements would need real
  `PopAchievement*` conditions.
* `DLC_TUT_MK_WEAK*`: no data object references it (no crc, no string in DLCWorld); the TU C++ must start it by enum index
  (Mourning King fight code). Text is provided, the trigger is not ported.
* `DLCGamePlayAddon` (0xA741C06B) is mostly achievement counters (+0xC mode, +0x14 count, +0x18 float; read by the
  `PopAchievement*` conditions through `0x8260DC20`). Its `TutorialMenuInfo` strings are the constructor defaults
  (`0x826AC598`), not hints.

## PC side
* Graph layout (PC == disc == TU): `Graph` embeds a `GraphRuleBook` at +8 (size 0x4C). A GraphRuleBook has handle arrays at
  +0x20 (static, from data) and +0x38 (dynamic); the PC code (`0x9BA8F0` ...) walks both. `AddRuleBook` = `rb+0x18 = handle(graph)`,
  push `handle(rb)` to the array at embedded+0x38 = graph+0x40. Packed array = `{data, count | cap << 14 | flags << 28}`,
  elements are handle records `{object, refcount, flags}`.
* Objects referenced only from opaque blobs are dropped after the entry loads: `ObjMgrFind(0xE2FD8089)` is null unless a
  strong handle exists (`LoadedObj_GetHandleById` before the load, as dlcworld.cpp does for the mission). hints.cpp holds
  handles to the addon and the rulebook and releases them when the DLCWorldComponent (0x8C450373) disappears.
* `HintsTick` runs from a PeekMessageA IAT hook (every 16 frames, main thread). `REPOP_HINTS=0` disables, `=diag` only logs.
* Text: `loc.cpp` NameFindHook answers misses for domain 0x9F36E49D (tutorial keys) and 0xBD56F760 (area codes X01..X0B) with a
  clone of a live NameMap entry (`DlcUiText`).

## Area / save names (X01..X0B)
`DLC_DIVISION_*` (13..23) are the area names: ENTRANCE, ALLEYWAY, WATERTANK, CHIMNEY, HAMMAM, AVENUE, GARDEN, TUNNEL,
TOMB, PROMENADE, BALLROOM. The TU code `0x82659E58` maps area ids 0x60AE0015 + {0,0xC,0x11,...} to "X01".."X0B" in the
same order; the assignment X0n -> n-th division is **inferred from that order**, not read from code.

## Area codes (save names)
The PC area code function (`GameMgr_AreaCode` 0x6D5790, area id at +0x14C, world id at +0x150) lacks the title update's
table (0x82659E58), so every Epilogue save got the world's code "X00". `AreaCodeHook` in loc.cpp adds it: 60AE0015, 21, 26,
2B, 30, 35, 3A, 3F, 44, 49, 4E -> X01..X0B. Checked in game: the entrance corridor reports 60AE0015 -> X01 -> "Entrance".
The area names follow the mission order DLC_01..DLC_11. Saves made earlier keep X00 = "Epilogue".

## Sprint hint in the arena (seen on Steam, 2026-12-21)
It appears about 0.5 s after the duel starts if the player gives no input. The King stands still while it is shown (18 s
without moving in one run); tapping SPACE dismisses it and he attacks. The "Clash Event" it promises is not ported.
