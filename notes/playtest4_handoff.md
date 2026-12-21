# Handoff after the 4th play-through (2026-12-21, Steam)

**Findings 1 (textures), 2 (banter) and 3 (fresco message) are done, see the end of this file. Continue with finding 4 (font glyphs).**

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

6. **"Bonus content" menu: start the Epilogue from the base game (user request).** The mod must not replace the normal game:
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
- Next: finding 4 (font glyphs), then 6 ("Bonus content" menu).
