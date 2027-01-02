# Textures, plates, frescoes and fonts of the Epilogue

What was wrong with these on PC, how the 360 does it and what the port does. Fights are in `clash.md`, conversations and hints in `epilogue_hints.md`.

## Shaders (black or missing surfaces)

- Cause: the game only looks shaders up in a precompiled cache and draws black on a miss. The DLC's own cache
  (`ekshadersxenoncompress_dlc.bin`) was never ported.
- Fix: `tools/shaders.py build` makes `out/pc/EKShadersPC_dlc.bin` (6326 shaders); `src/dlc/shaders.cpp` serves them on a
  miss and compiles any other key at run time (~16-30 ms each). `pctest.py` and `install_pc.py` ship the pack.
- Checked: `shaders.py verify` 7691/7691 PC blobs identical; 43/43 sampled shaders compiled in game equal the pack. Before /
  after screenshots: Water Tank save (goo) and the hallway after the first cutscene (black areas behind the gate and the
  window) on Steam. New game on GOG with `out/pc` runs with the same shaders. The pack built from the GOG cache is
  byte-identical.
- Keys 0x1a-0x27 are asked for at startup, by the base game without the pack too, and no cache has them: ignore. They are the 14 `EKFramejob...` shaders (Blend to DynamicAO). Their sources in the PC's
  cache have render states only and no code (read in the cache, 2027-01-02), so there is nothing to compile. The log has one line for all of them; up to v1.0.0-rc4 it had a `MISSING` line for each. Any other `MISSING` key is a fault.
- Base game with the DLL: only checked up to the main menu and load list.

## Goo in the Hammam, grass in the Garden

Both were data that stayed big-endian: a black square, and a crash on the way down from the Hammam.

- Crash: going down from the Hammam loads DLC_07 Garden. Two of its objects were traced as byte arrays and stayed big-endian:
  - CompiledGrassPattern (in GrassPattern 0xDE0FC01F): `CreateVertexBuffer` got a garbage size (crash at Steam 0x490F0B). Plain u32 swap,
    handler `grass_pattern` in `tools/convert_handlers.py`.
  - CompiledGrassInstance (in 5 Garden entities and 1 Ballroom entity): a garbage count overflowed an array of 0x100-byte elements (Steam 0x4DD420,
    crash in the element constructor). The 360 data has quads, the PC triangles, so the blob grows; `convert_grass_instance`, checked on 4 base-game
    pairs (LR3, HC6): same length, layout matches.
- Goo: OB6_GOO_ChallengeGooRising (Mesh 0x2DC38000, Entity 0x2C524A8B) stayed big-endian: `split_compiled_meshes` and `swap16_blob_runs` (since 2026-12-24 `convert_split_blobs`; the 16-bit swap was wrong). Checked on the
  base twins (OB6_NaturalBowl_LU): 36 and 16 bytes differ, no other object gets worse.
- `LogAddressSpace` (`src/core/diag.cpp`) logs free address space before the DLC entry and at a crash: about 1 GB free when the Garden loads, so memory
  was not the cause.

- **Goo that comes out of the floor in the Hammam is a trap of the game, no fault.** Seen beside the Prince at the save of area 5 (Steam, 2026-12-30), twice in 15 s at the same times in two
  runs. The 360 data of the area has the objects `DLC_05_BBL_Hammam_Tremor_*`, `TRP_Tremor_Attack` and `GFX_TRP_Tremor`; Tremor is one of the game's kinds of trap. That these objects are what
  was seen is concluded from the names. Not compared with the 360 on screen.

## Energize plates

- Facts: the title update adds only three names for it: `MagicPlateEnergizeComponentParams` (F61CDF0B, 72 bytes on the 360, create 0x8262F2B8, parent
  `MagicPlateReboundComponentParams`), `EnergizeObject` (CF2D0F0A, 176 bytes, create 0x8262F370) and the enum entry `MagicType_Energizer`
  (value 6 in the TU enum table, after the base game's types). PC has the base plates and the states
  `MagicReboundSubstate_*` / `CGST_Magic_Rebound*`.
- Today on PC the params object is a native-prefix stand-in: the Rebound part (18 bytes) is read, the other 128-284 bytes stay an opaque blob.
  `EnergizeObject` is a stand-in too.
- Cause: not the magic type (the plate works with the enum entry missing). The plate only launches when the plate it leads to is on, and
  `PWR_Rebound_013` was off: the DLC world starts with all powers off, and the title update's `DLCGamePlayAddon` (TU 0x8268D9F8) then
  turns powers 1-5 and all traps on. The addon is a stand-in on PC. `src/world/energize.cpp` now does it when it finds one of them off (new start, or
  an older save).
- Also ported there: the timed walls (`EnergizeObject`), with their appearance and warning effects.
- Crash found on the way: scenes that award a DLC achievement (Hammam plate, Garden checkpoint 005, the ending) read through an empty handle. Guarded in
  `src/ui/hints.cpp`.
- Tested with the Hammam save: launch, flight, walls and achievement guard on GOG and Steam; walls warning and expiring on GOG only; new start on GOG
  (powers and 6 traps on).
- Confirmed by hand on Steam: the plates work, also after saving and loading, up to the end of the Epilogue. Not looked at in particular: a wall staying while
  the Prince or Elika stands on it, traps being on from the start in areas 01-04.
- The replayed cutscene: its trigger `DLC_05_BBL_TRG_PowerIntro` has no `SaveGameComponent`, in the 360 forge neither, so nothing records that it
  played. The power itself is saved, so the plate already glows. Looks like the DLC's own behaviour; not compared with a running 360 build.

## Fresco message

- 10 frescoes ("Ormazd" plaques), two each in areas 03, 05, 07, 09, 11. Scene `DLC_nn_SCE_Ormazd_0m` fires a `DLCFrescoEventSeed`.
- TU: `DLCGamePlayAddon` (0xA741C06B) listens (0x82693630), counts at +0x10 and shows its `TutorialMenuInfo` through
  `TutorialMenuHandler_m`+0x74 (0x82813F28 = PC 0x7BC370). Port: slot 9 (Fire) of the seed in `src/ui/hints.cpp`. The counter is only for
  the achievements and is not ported.
- NameMap keys are the crc32 of the **upper-case** name; `DlcUiText` hashed the name as written, which only worked for all-caps names.
- Checked: message with "Press [SPACE] to continue" on Steam (screenshot; SPACE closes it) and GOG (log), by the plaque's own trigger.
- Jingle (`DLC_Fresque_PickedUp_Jingle` and two more): the plaque's SFX rule sets variable E88CA40B, the music addon's rule stops the
  platforming music and plays 0x477A66. All classes are native on PC. Heard faintly by the user, not measured.
- Music: `DLC_Puzzle` belongs to area 07 (Garden). What plays before it is `DLC_Platforming_And_Challenge` and `DLC_Fight`.
- Black tentacle, settled: material, noise and skeleton are byte-identical to the PC base game; its goo textures match (block
  colours correlate > 0.995, mean difference < 0.5 of 255). The 58 different mesh bytes are in the tail, which differs in all DLC copies of
  base meshes.

## Subtitle font

- Cause: subtitles use the third Magma font, not Text/Title (those are identical on both platforms). Xbox: `MagmaFontEngXBOX`
  ("Eng XBOX 32"), which has U+2018/U+2019. PC: `MagmaFontEngPC` ("Eng PC 32"), which lacks exactly those two (it has U+201C/U+201D,
  which the Xbox font lacks). The base game's English text has U+2019 in 122 places too, so those lines are fixed as well.
- Fix: `src/ui/font.cpp` hooks `MagmaMftFile::Serialize` (0xAC30A0) and adds two glyph records that point at the second mark of the
  double quotes in the existing texture. `PrintableText` is gone: the DLC text is shown as shipped. English was the only one of the
  7 European DLC languages with missing glyphs.
- Format of the font blob: comment at the top of `font.cpp`. The bytes after the lookup table (texture reference) are needed:
  overwriting them crashes the font parser at 0xC4A426.
- Checked: offline on the Steam and GOG font data; on screen on Steam ("Okay, so you're angry." in the opening cutscene); GOG loads,
  patches the font and reaches the first subtitle (not looked at on screen).

## A fault of our own worth remembering

`DuelTick` kept raw pointers to spawners and read them later; moving on unloads the old area, and the pointers dangled (crash near the end of the Water Tank). A tracked
spawner is looked up again through its entity's id before each read (`duel.cpp`). `UNSEALED_TEST_TRACKALL=1` tracks every spawner to provoke this.

## WorldSection01: main-game content in the DLC (2026-12-31, only the files were compared)

`DataPC_DLCWorld.forge` has the DLC world itself (`DLCWorld`), the eleven areas `DLC_01` to `DLC_11`, and `WorldSection01_LU` (b726c8ed), the largest of all: 10,360 objects, 165 MB unpacked.

* **Mostly the main game:** 9,437 objects are in no other file of the DLC, and 9,414 of these have the id of an object of the PC's main game. They come from all over it, most from the
  `DE3` and `DE3C` areas (desert, temple). 4,722 are sounds, 2,325 animations, and 852 entities: story scenes (`*_SCE_SE_*`, `*_SCE_CIN_*`), tutorials (`TUT`, `*_SCE_TUTO_*`), and effects (`GFX`).
  Examples: `ACT3_SCE_SE_AhrimanWhisperings_DesertTree1`, `DE3A_A3_SCE_SE_KillSacredTree`, `LR3_CIN_005_DeathOfWarriorKing`.
* **Not only leftovers:** 23 objects are new. Besides the section and eight `CameraEditorHelper`: `PWR_Rebound_006` to `_009`, `_011`, `_012`, `World_Achivement_LDD_1` and `_2` (named by `Ach_LDD_2` and `Ach_LDD_3`
  in `DLCWorld`), `DLC_01_CIN_LO_First_fight_intro_PoseRef`, `DLC_04_ReverbPortal_CaveWide_Out`, `DLC_05_Reverb_Tunnel_In`, `GFX_DLC_Sand_SmallZone_1direction_011`, `DLC08_OBJ_Band_01_004`,
  and `JumpHelper_001`.
* **What it is (guess):** the part of the world that belongs to no area. The DLC's world was made from a copy of the main game's, whose scenes stayed in it, and the 23 were put there by hand or by mistake.
* `DLCWorld` names the section, so the game knows it. Not known: whether and when it is loaded (our log does not say), and whether the Epilogue can start any of its main-game scenes.
* **161 sounds in it have no data in our port:** the PC's header has them in memory (159 have a version for each language, so mostly voices), the 360 streams them, and the converted object does not name the resource. No entity
  was found that uses 155 of them; the others belong to main-game scenes like the examples above. If one of these scenes ever plays, they would probably be silent (guess). `link_resources` in
  `tools/audio.py` could add the data, as it does for the PS3's files.
* To look into: log when b726c8ed is loaded, start one of its scenes with `UNSEALED_TEST_SCENE`, and compare its entities with the PC's to see what the DLC changed in them.
