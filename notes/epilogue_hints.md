# Epilogue tutorial hints and DLC UI strings

## What the title update (TU) does
* **Text.** The DLC hints are named `DLC_TUT_SPRINT`, `DLC_TUT_SPRINT_EXIT`, `DLC_TUT_MK_WEAK`, `DLC_TUT_MK_WEAK_EXIT`.
  The base tutorial table (`LocMagmaTutorials_MGB`, NameMap domain `0x9F36E49D`, key crc32(name)) has none of them, and the
  converted DLC forges carry none either (scanned every FILEDATA object of DLCWorld, DLCWorld_Ext, lod_dlc).
  The TU builds its own table in code: fn `0x824466C8` fills a map `{language, variant 0|2, LocStringId}` -> wstring
  (variant 2 = PS3 duplicate). `LocStringId` is a reflected enum (names + crc32 at `0x82D30860`, 24 entries: 0 DLCTitle ...
  5 DLCCollectedFrescoText, 9..12 the four hints, 13..23 `DLC_DIVISION_*`). Languages 1 en, 2 fr, 3 es, 5 de, 8 it, 9 ja,
  11 ko, 13 nl (same enum as the LocalizationPackage language). `tools/gen_dlc_strings.py` extracts it into
  `src/ui/dlcstrings.inc`.
* **Rule.** `DLCGraphAddon` objects (5) add a `GraphRuleBook` (+ variables) to an existing graph when the DLC world
  component activates (addon vtbl +0x38 = `0x821B0000` -> `Graph::AddRuleBook` `0x82444730`; +0x3C removes). Only 0xE2FD8089
  touches hints: rulebook 0xE2FD808A -> TutorialGraph 0x14A38039; rules `DLC_Sprint_Rule` (GenericRule: Boolean, FightArena,
  PopState conditions -> `TutorialExecution` with `TutorialMenuInfo{"DLC_TUT_SPRINT","DLC_TUT_SPRINT_EXIT"}`) and a
  `DLC_POP..._Disable_Rule`. See "Graph addons" below for the others.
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

## Graph addons (src/dlc/graphs.cpp)
| addon | rulebook | graph | variables | content |
|---|---|---|---|---|
| E2FD8089 | E2FD808A | 14A38039 TutorialGraph | 0 | sprint hint |
| C2DA006F Voices_Graph | C2DA0070 | 0D4BC26A VoiceGraph | 2 | REACT (Elika saves, magic dash ..), ODD (150 on-demand dialogue rules by area, talk key T), ONOS (fight sounds) |
| AB5D411F | AB5D411B DLC_Audio_Book | DA22E3A4 PopAudioGraph | 3 | puzzle music, final section, fresco pickup jingles |
| D2B90002 | B3244018 | 6FAB4001 FXGraph | 0 | actor effects |
| E6128005 | E2DE000F DLCAchievementBook | 20BBC006 AchievementSet | - | not applied: its PopAchievement* conditions are stand-ins on PC |

* Hold the addon and rulebook handles **before** the DLCWorld entry loads (`ArmGraphAddons`, called from dlcworld.cpp). They are only
  referenced from opaque blobs, and the message pump does not run during the first load.
* A graph reset (load a save, new game, back to the menu) **empties the dynamic rulebook array** (GraphRuleBook slot 13,
  0x9AC520). The rulebooks are attached again in the same frame, from slot +0x3C of the DLCWorldComponent, which the engine calls for every
  world component at the start of each frame (PC 0x84D540, TU 82197920 -> 82189DC8). Taking them out: the engine's `Graph::RemoveRuleBook` (0x9BD8A0).
* Variables: GraphVariable (vtbl, id, f32 value +8, f32 default +C). Rules find them through a handle by object id; the graph's
  array at +0x54 is for its reset (slot 12) and destructor, which **frees** them. So create them with the class's create
  function and mem = null (heap). `ClassManager::CreateObject` outside of a load returns the loader's scratch memory.
  Append with the engine's `PtrArray_Add` 0x430A70, or the graph's destructor crashes at exit.
* Dialogue conditions: GameMgr (0x6C83E0) +0x138 = current section id, +0x16C = active dialogue tags (crc32 of e.g.
  "DLC02_ODD_01_START"). The tags are kept in the save.
* `UNSEALED_GRAPHS=0` switches the addons off for tests.

## Talk prompt (key T, bottom left)
- `TalkPrompt_Allowed` (PC 0x6AE950, called by 0x6B25F0) shows it only when the story progress (GameMgr +0x164) is 2. The Epilogue runs
  at 4 (set in `energize.cpp`, as the TU does); the TU's version (0x826215B0) accepts 2 or 4. `src/ui/hints.cpp` redirects the call at
  +0x41 so that the check sees 2 for 4. The conversation on offer is at `[0xF37F6C]`+0x204 (0x6A1FE0 returns its line id).
- Patch loads on GOG. The user saw the prompt on Steam (2026-12-22). The log line
  "hints: talk prompt asked for at story progress N" tells.
