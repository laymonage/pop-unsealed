# Handoff after the 4th play-through (2026-12-21, Steam)

Branch `epilogue-playtest3` (not merged to main). The build of this branch is installed in the Steam folder; run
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

## Also open
Per-difficulty duel data (`DLCBehaviorAddon` 826c0780, `GoDuelDataAddon`), `DLC_TUT_MK_WEAK` hint (text, no known trigger),
2 missing dialogue sounds, this session's fight and hints not re-tested by hand on GOG.
See `epilogue_hints.md`, `pc_engine_map.md`, `dlc_class_serialize.md`.
