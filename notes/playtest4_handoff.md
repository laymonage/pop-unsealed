# Handoff after the 4th play-through (2026-12-21, Steam)

**Findings 1 (textures), 2 (banter) and 3 (fresco message) are done, see the end of this file. Continue with the Energize plate (last section): it blocks the story. Then finding 4 (font glyphs).**

Merged to `main` on 2026-12-21 (local only, not pushed). That code is installed in the Steam folder; run
`python tools/install_pc.py uninstall` before any `pctest` run and reinstall afterwards.
User's log: `out/pctest/user_run4_20261221/`, copies of the user's saves from this run in its `saves/`. The real save folder
is the user's: load only. Test recipes (load a save through the menu, New Game to the duel): docstring of `tools/pctest.py`.
Clicks in the load list depend on the row, and the list now has more saves than when the recipe was written.

## Confirmed working by the user
New game -> King's cutscene -> fight won without test aids -> on past the arena. Elika gets up (no issues noticed).
Saves are named "Alleyway", "Water Tank", "Chimney". Normal combat QTEs work.

## Findings to work on ("Lead" = not verified)
1. **Missing textures.** The black-blue goo (corruption) on the walls; very visible when loading the first Water Tank save
   (`2026-12-21 13h02m57s Water Tank`). Probably also at the start: after the first cutscene, where Elika runs off, the end
   of the hallway is black. Cause not investigated.
   Lead: compare materials/textures/shaders of those meshes with the recompiled 360 build; check for unconverted or
   unresolved texture and material references.
2. **Prince/Elika do not talk during normal gameplay**, e.g. no line after Elika's help with a double jump.
   Cause not investigated. The user's log assigns only 12 DLC strings in the whole run.
   Leads: missions `02_ODD`, `04_ODD`; `PlayVocalizationExecution2` (native prefix read, 1 trailing byte unknown);
   the DLCGraphAddons that are not applied (0xAB5D411F, 0xC2DA006F, 0xD2B90002; 0xE6128005 = achievements, do not apply
   blindly). Find out first whether the 360 build plays base-game or DLC lines there.
3. **First fresco shows no "You've discovered a new fresco."** The text is LocStringId 5 `DLCCollectedFrescoText`, already in
   `src_pc/dlcstrings.inc`. Nothing triggers it: `DLCFrescoEvent` / `DLCFrescoEventSeed` / `DLCGamePlayAddon` are TU-only
   classes and only stand-ins on PC.
4. **Apostrophe: the user does not want the subtitle text changed.** Today `PrintableText()` in `src_pc/loc.cpp` replaces
   U+2018/2019/201C/201D/2013/2014 with ASCII, because the PC fonts MagmaFontText/Title have no U+2018/2019 (they have
   U+2026 and U+00E9). Wanted: compare with the 360 fonts (base Data360.forge, DLC forges, title update). If a 360 font has
   the glyphs, add them to the PC font (or ship that font) and then remove PrintableText. If not, find out how the 360
   draws them (fallback or mapping in code) and port that. Keep PrintableText until the replacement works.
5. **Clash event (later).** It is specific to the Epilogue: `DUELCOMPLEXATTACK_Clash`, `DuelEventType_RequestClash`,
   `DuelEventType_WonClash`, `DuelDamageType_Clash` and `ChargeAction` are in the title update and not in the PC exe. (PC only
   has `ClashWeapon` / `ClashJumpAttack`, weapons meeting.) The arena's sprint hint refers to it. About 210 KB of new or changed duel code.

6. **(Done 2026-12-22, see "Bonus content menu" at the end; not played by hand yet.)** **"Bonus content" menu: start the Epilogue from the base game (user request).** The mod must not replace the normal game:
   today `scimitar.ini` (`/world:DLCWorld`) makes the exe boot straight into the Epilogue.
   Wanted, as on the Xbox (described by the user): main menu gets a new entry "Bonus content" above "Extras" -> "Bonus content"
   screen listing the available DLCs (only the Epilogue was released) -> selecting it opens a pop-up "Select between the two
   following options, or press (button) to cancel." -> "New game" or "Load game".
   Facts found:
   - The title update has the texts in all its languages, as UTF-16BE strings in `out/x360/tu.pe`: "Bonus content" 0x82030558,
     "Select between the two following options, or press " 0x82030440 + " to cancel." 0x820304A8 (other languages just
     before them). `tools/gen_dlc_strings.py` shows how such strings were extracted.
   - The PC menu data already contains a "Bonus content" text: `DataPC.forge` / Game Bootstrap / object 9F4EC01F.
   - The PC exe has `DownloadableContentMenuHandler_m` (string 0xD5C050, one pointer to it at 0xE74030); the 360 disc exe has it
     too (0x82048F48), the title update has a changed copy (0x8204D37C).
   Not known yet: whether the PC handler does anything or its screen is complete; how the TU shows the entry; how the TU
   switches from the menu to DLCWorld; whether the base game and Epilogue saves share one Load list on the 360.
   Work: (a) reach the dormant screen on PC; (b) load DLCWorld from the menu without the command line, and return to the
   base game afterwards; (c) make every DLL hook depend on "Epilogue is running" instead of the command line, and check that
   the base game (new game, load, saves, area names, hints) is unaffected with the mod installed; (d) drop the scimitar.ini
   step from `tools/install_pc.py`, keeping it as a test option because `pctest` relies on it.

## Also open
Per-difficulty duel data (`DLCBehaviorAddon` 826c0780, `GoDuelDataAddon`), `DLC_TUT_MK_WEAK` hint (text, no known trigger),
2 missing dialogue sounds, this session's fight and hints not re-tested by hand on GOG.
See `epilogue_hints.md`, `pc_engine_map.md`, `dlc_class_serialize.md`.

## Textures: done 2026-12-21 (merged to `main`)

- Cause: the game only looks shaders up in a precompiled cache and draws black on a miss. The DLC's own cache
  (`ekshadersxenoncompress_dlc.bin`) was never ported.
- Fix: `tools/shaders.py build` makes `out/pc/EKShadersPC_dlc.bin` (6326 shaders); `src_pc/shaders.cpp` serves them on a
  miss and compiles any other key at run time (~16-30 ms each). `pctest.py` and `install_pc.py` ship the pack.
- Checked: `shaders.py verify` 7691/7691 PC blobs identical; 43/43 sampled shaders compiled in game equal the pack. Before /
  after screenshots: Water Tank save (goo) and the hallway after the first cutscene (black areas behind the gate and the
  window) on Steam. New game on GOG with `out/pc` runs with the same shaders. The pack built from the GOG cache is
  byte-identical.
- Keys 0x1a-0x27 are logged as MISSING at startup. The base game without the pack asks for them too and no cache has them: ignore.
- Base game with the DLL: only checked up to the main menu and load list.
- The black tentacle in the Water Tank save (`GFX_Alchimist_Goo_Tantacle_Generic`): material, noise and skeleton equal the PC
  base game's byte for byte; textures not compared, mesh differs in 58 bytes near its end. sage says it is just black.
- `out/pc_gog` is stale (old conversion, crashes at load: "opaque: obj 7CAD0104 bad blob length"). Use `out/pc` for GOG too.
- Test switches: `REPOP_TEST_NOSHADERS=1` (no pack), `REPOP_TEST_SHADERCOMPILE=N` (compile every N-th entry and compare).
- Fast look at the hallway: `REPOP_TEST_SPEED=5 REPOP_TEST_TELEPORT="999:0,0,0" python tools/pctest.py dlc 54 --shots "48,52"`.

## Banter: done 2026-12-21 (merged to `main`)
- Cause: the title update attaches the Epilogue's dialogue rules to the base game's VoiceGraph; nothing did so on PC.
  `src_pc/graphs.cpp` now does it, also for music and effects. Details: "Graph addons" in `epilogue_hints.md`.
- Checked on Steam: talk key (T) conversations with camera, voice and subtitles; lines on Elika's rescues and boosts; quit to
  the menu; clean exit; new game to the King's duel with the sprint hint. On GOG: T conversations and clean exit.
- Not checked: removing the addons when the DLC world unloads (it never does while the game boots into DLCWorld), puzzle music, fresco jingle, added effects, fight sounds, other areas, whether the lines are the same as on the 360.
- Next: finding 3 (fresco message).

## 5th play-through (2026-12-21, Steam): crash near the end of the Water Tank, fixed
- Log, dump: `out/pctest/user_run5_20261221/`. User's saves before the tests: `out/pctest/user_saves_before_fresco_20261221/`.
- Cause: our own diagnostics. `DuelTick` kept raw pointers to the spawners that had been asked for an enemy and read them every 60
  frames; after a fight, moving on unloads the old area and the pointers dangle. Older builds had it too; it depended on luck.
- Fix: a tracked spawner is looked up again through its entity's id before each read, and dropped when it is gone (`duel.cpp`).
- Checked on GOG: with `REPOP_TEST_TRACKALL=1` (track every spawner) quit to the menu: 25 spawners dropped, no crash. Not repeated:
  the user's exact path (fight in the Water Tank, then walk on to the Chimney); warping there does not unload the old areas.
- User: dialogue on T and on Elika's help works; goo looks right; more music than before.

## Fresco message: done 2026-12-21
- 10 frescoes ("Ormazd" plaques), two each in areas 03, 05, 07, 09, 11. Scene `DLC_nn_SCE_Ormazd_0m` fires a `DLCFrescoEventSeed`.
- TU: `DLCGamePlayAddon` (0xA741C06B) listens (0x82693630), counts at +0x10 and shows its `TutorialMenuInfo` through
  `TutorialMenuHandler_m`+0x74 (0x82813F28 = PC 0x7BC370). Port: slot 9 (Fire) of the seed in `src_pc/hints.cpp`. The counter is only for
  the achievements and is not ported.
- NameMap keys are the crc32 of the **upper-case** name; `DlcUiText` hashed the name as written, which only worked for all-caps names.
- Checked: message with "Press [SPACE] to continue" on Steam (screenshot; SPACE closes it) and GOG (log), by the plaque's own trigger.
- Test: `REPOP_MANUAL_MENU=1 REPOP_TEST_TELEPORT="3:-119.97,-71.1,33"` + the load-a-save clicks (second plaque of area 03; the first is at
  32.99,-96.01,45.3). A plaque already collected in the save stays silent.
- Jingle (`DLC_Fresque_PickedUp_Jingle` and two more): the plaque's SFX rule sets variable E88CA40B, the music addon's rule stops the
  platforming music and plays 0x477A66. All classes are native on PC. Heard faintly by the user, not measured.
- Music: `DLC_Puzzle` belongs to area 07 (Garden). What plays before it is `DLC_Platforming_And_Challenge` and `DLC_Fight`.
- Black tentacle, settled: material, noise and skeleton are byte-identical to the PC base game; its goo textures match (block
  colours correlate > 0.995, mean difference < 0.5 of 255). The 58 different mesh bytes are in the tail, which differs in all DLC copies of
  base meshes.
- Next: the Energize plate below, then finding 4 (font glyphs), then 6 ("Bonus content" menu).

## 6th play-through (2026-12-21, Steam): the purple Energize plate does nothing - FIXED, see "Energize plate: result" below
- `epilogue-fresco` is merged to local `main` (not pushed) and installed on Steam. User confirmed the fresco message and got from the Water Tank through
  the Chimney without a crash. Log and saves: `out/pctest/user_run6_20261221/`; the newest save is `2026-12-21 17h41m39s Hammam`
  (area 05). The user says it is right next to the plate, but loading it starts the plate's intro cutscene (see below), so a test run has to
  wait for it or skip it before the Prince can be controlled.
- Finding: pressing the Elika button on the plate does nothing. Expected: it launches the Prince and Elika to the next plate.
- Facts: the title update adds only three names for it: `MagicPlateEnergizeComponentParams` (F61CDF0B, 72 bytes on the 360, create 0x8262F2B8, parent
  `MagicPlateReboundComponentParams`), `EnergizeObject` (CF2D0F0A, 176 bytes, create 0x8262F370) and the enum entry `MagicType_Energizer`
  (value 6 in the TU enum table, after the base game's types). PC has the base plates and the states
  `MagicReboundSubstate_*` / `CGST_Magic_Rebound*`.
- Today on PC the params object is a native-prefix stand-in: the Rebound part (18 bytes) is read, the other 128-284 bytes stay an opaque blob.
  `EnergizeObject` is a stand-in too.
- Leads (not verified): PC code that switches on the magic type probably ignores 6; find it through the Rebound type and compare with the changed TU
  functions (`out/x360/fdiff.json`). A first step could be to let the plate act as a Rebound plate, if its target data allows it, to see how much is
  missing before porting the Energize behaviour (`EnergizeObject`, probably the walls/platforms `DLC_LDM_Hammam_EnergizeWall*`).
- **Second finding: the plate's intro cutscene replays after loading** the Hammam save, although the user had watched it before saving. During the
  replay the plate already glows as active; it should only light up when the Prince punches it in the cutscene. Not known whether the DLC itself
  does this or our port causes it. Not investigated.
  - Two separate questions: why the cutscene plays again, and why the plate is already active. The plate being active suggests that part of the
    progress was saved and part was not (guess).
  - To tell a DLC quirk from a port bug: do the same in the recompiled 360 build (watch the cutscene, save, load), if it gets that far.
  - Leads (not verified): what the cutscene's trigger or scene in `DLC_05_BBL_Hammam_LU` checks before it plays (a mission item, a checkpoint or
    `GameStateData`), and whether that state is in the save. It may depend on TU-only stand-ins such as `DLCGameStageEvent`,
    `DLCGamePlayAddon` or `EnergizeObject`, which do nothing on PC. It may also be a result of the plate not working, so check again after porting it.

### Energize plate: result (2026-12-21, branch `epilogue-energize`, not committed)
- Cause: not the magic type (the plate works with the enum entry missing). The plate only launches when the plate it leads to is on, and
  `PWR_Rebound_013` was off: the DLC world starts with all powers off, and the title update's `DLCGamePlayAddon` (TU 0x8268D9F8) then
  turns powers 1-5 and all traps on. The addon is a stand-in on PC. `src_pc/energize.cpp` now does it when it finds one of them off (new start, or
  an older save).
- Also ported there: the timed walls (`EnergizeObject`), with their appearance and warning effects.
- Crash found on the way: scenes that award a DLC achievement (Hammam plate, Garden checkpoint 005, the ending) read through an empty handle. Guarded in
  `src_pc/hints.cpp`.
- Tested with the Hammam save: launch, flight, walls and achievement guard on GOG and Steam; walls warning and expiring on GOG only; new start on GOG
  (powers and 6 traps on).
- Not tested: standing on a wall (it must stay while the Prince or Elika is on it), the other plates (Hammam, Tomb, Ballroom), whether traps being on
  from the start changes areas 01-04, saving and loading after the plate.
- The replayed cutscene: its trigger `DLC_05_BBL_TRG_PowerIntro` has no `SaveGameComponent`, in the 360 forge neither, so nothing records that it
  played. The power itself is saved, so the plate already glows. Looks like the DLC's own behaviour; not compared with a running 360 build.
- Test: `SECS=66 SHOTS=54,64 bash tools/scenarios/from_save.sh --combo "44-60:0x57+0x20*0.8 0x45 0x45 ..."` (about 40 x `0x45`), with a copy of the save folder in
  `out/pctest/docs` (`--docs`). `REPOP_TEST_SPEEDSECS=N` limits the speed-up to the first N seconds. Prefix `G=` (empty) for Steam.
- Next: finding 4 (font glyphs), then 6 ("Bonus content" menu).

## 7th play-through (2026-12-21, Steam): goo is a black square, crash when dropping below the Hammam - fixed in the converter

Confirmed by the user: Energize plates work; saving and loading work. Logs and saves: `out/pctest/user_run7_20261221/`.

- Crash: going down from the Hammam loads DLC_07 Garden. Two of its objects were traced as byte arrays and stayed big-endian:
  - CompiledGrassPattern (in GrassPattern 0xDE0FC01F): `CreateVertexBuffer` got a garbage size (crash at Steam 0x490F0B). Plain u32 swap,
    handler `grass_pattern` in `tools/convert_handlers.py`.
  - CompiledGrassInstance (in 5 Garden entities and 1 Ballroom entity): a garbage count overflowed an array of 0x100-byte elements (Steam 0x4DD420,
    crash in the element constructor). The 360 data has quads, the PC triangles, so the blob grows; `convert_grass_instance`, checked on 4 base-game
    pairs (LR3, HC6): same length, layout matches.
- Goo: OB6_GOO_ChallengeGooRising (Mesh 0x2DC38000, Entity 0x2C524A8B) stayed big-endian: `split_compiled_meshes` and `swap16_blob_runs` (since 2026-12-24 `convert_split_blobs`; the 16-bit swap was wrong). Checked on the
  base twins (OB6_NaturalBowl_LU): 36 and 16 bytes differ, no other object gets worse.
- Tests (GOG, `out/pctest/docs` copy of the 20h36 Hammam save, teleport to 260.8, 65.25, -124.6): the Garden and then the Tunnel load, no crash.
  Not seen on screen: the goo (the plate save's cutscene moves the Prince back; the later save has it lowered) and the grass (teleporting deeper
  leaves the streamed area).
- Not tested by the user yet: a wall staying while you're on it, the early areas on a new game.
- `LogAddressSpace` (`src_pc/diag.cpp`) logs free address space before the DLC entry and at a crash: about 1 GB free when the Garden loads, so memory
  was not the cause.

## 8th play-through (2026-12-21, Steam): through the Garden and the Tunnels to the Ballroom; blocked at the King fight

The grass/goo fixes are in commit 7e7f8ea (branch `epilogue-energize`, not merged). The user cannot push the King over the ledge in the Ballroom
boss fight: it needs the clash event (item 5 above), which is not ported. This is now the next item, ahead of the font glyphs and the
"Bonus content" menu. Starting points: item 5, `src_pc/duel.cpp` (already-ported duel code), the 360 TU (`out/x360/tu.pe`, classes in
`out/x360/classes_tu.json`). Save just before the King fight (copy of the user's): `out/pctest/user_run8_20261221/2026-12-21 22h48m23s Ballroom.PoPSavedGame`;
put it in `out/pctest/docs/Prince of Persia/Save` for tests. The user confirmed the Hammam goo looks right.

## Font glyphs: result (2026-12-22, branch `epilogue-font-glyphs`)
- Cause: subtitles use the third Magma font, not Text/Title (those are identical on both platforms). Xbox: `MagmaFontEngXBOX`
  ("Eng XBOX 32"), which has U+2018/U+2019. PC: `MagmaFontEngPC` ("Eng PC 32"), which lacks exactly those two (it has U+201C/U+201D,
  which the Xbox font lacks). The base game's English text has U+2019 in 122 places too, so those lines are fixed as well.
- Fix: `src_pc/font.cpp` hooks `MagmaMftFile::Serialize` (0xAC30A0) and adds two glyph records that point at the second mark of the
  double quotes in the existing texture. `PrintableText` is gone: the DLC text is shown as shipped. English was the only one of the
  7 European DLC languages with missing glyphs.
- Format of the font blob: comment at the top of `font.cpp`. The bytes after the lookup table (texture reference) are needed:
  overwriting them crashes the font parser at 0xC4A426.
- Checked: offline on the Steam and GOG font data; on screen on Steam ("Okay, so you're angry." in the opening cutscene); GOG loads,
  patches the font and reaches the first subtitle (not looked at on screen). `out/pc_gog` is outdated (no shader pack): test GOG with `out/pc`.
- Next: 6 ("Bonus content" menu); the clash (5) is optional.

## Bonus content menu: result 2026-12-22 (branch `epilogue-bonus-menu`)

The game now starts normally with the mod installed; main menu -> Bonus content -> Epilogue -> New game / Load game. New game or Load game in the main
menu selects the base game again. `install_pc.py install` no longer writes `scimitar.ini`; `--boot` does (direct boot into the Epilogue, tests only).
Code: `src_pc/bonus.cpp` (menu, page, pop-up, save list), `SelectGame` / `SwitchDone` in `src_pc/dlcworld.cpp` (the switch).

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
Not tested: a real autosave after a switch, gamepad in the new page and pop-up, other languages, long play after a switch, the credits' way back to the menu.

Test recipe (seconds, keyboard, GOG and Steam): `--noini --docs out/pctest/docs --press "19:0x0D,22:0x28,22.6:0x28,23.2:0x28,24:0x0D,28.5:0x0D,30:0x28,31.5:0x0D,40:0x0D"`
loads the first Epilogue save (in game at ~50); `52:0x1B` and `--clicks "55:0.5,0.71;58:0.43,0.575"` quit to the main menu (~73, the cursor is still on Bonus content).

### After the first hand test (2026-12-22)

- Page film: the Bonus content page uses the Load page's film (pregame+0xCC, playing flag +0x114) as on the Xbox. The Load page must not queue the same
  film in the frames after it ended (black background): 30 frames wait.
- No loading screen of our own any more: the switch (about 20 ms and 6 frames) runs while the pop-up closes. New game shows "Loading / Epilogue"
  (key baef29d8 7985954b "Into The Storm" is answered with the word for Epilogue while the Epilogue is selected).
- Pop-up: see "Pop-up as on the Xbox" below.
- Menu input: 0xAB8E40 asks each device for pressed / released buttons 0..3 = A, X, Y, B (codes 0x200, 0x202, 0x203, 0x201). The pop-up acts on the release,
  and only of the button remembered in MenuMgr+0x94.
- Tested: GOG New (Space), Load (R), cancel (Esc) and reopen, Back; Steam Load, quit, base New game ("Into The Storm", opening plays), Extras, click on Load.

### Pop-up as on the Xbox (2026-12-22)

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
- Not tested: gamepad (X = Load, B = cancel), other languages (long spoiler text), a real completed profile.

## Menu music and early start after a switch (2026-12-22)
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
