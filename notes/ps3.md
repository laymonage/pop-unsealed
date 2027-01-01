# The PS3 version of the Epilogue

What the PS3's files look like against the Xbox 360's, how the converter reads them, and what the comparison says about the port. Work in progress on branch `ps3-dlc`.
Each statement says how it was checked: *measured* (a script compared the files), *read*, *seen in the game*, or *guess*.

## The packages (measured)

* The Europe (BLES00389) and USA (BLUS30214) packages have byte-identical `USRDIR/dlc1` files: the same nine forges as the 360 and `ekshadersps3compress_dlc.bin`.
* Only the PKG's own encryption is on them. `dlc1key.edat` is the one file with a licence; nothing in the forges needs it.
* The PS3 game's digital version (NPUB30424) contains a `dlc1` folder too, of the same sizes but another build (other hashes). Not supported: objects without a map, the conversion ends with three problems.
* **The main game's updates (1.01 for BLES00389, BLUS30214, BLJM60107, and BLKS20100) are of no use for the port's data:** they have no forge, shader, sound, or text of the Epilogue. They contain the
  executable (`game.self`, 21.8 MB, with a small `EBOOT.BIN`), on the European and American ones `LinkApp.ppu.self`, the trophies, `scimitar_ps3.ini` (ordinary start options), and system messages. All but the executables
  are the same in the four. By the digests in the headers the game's program is the same for Europe and the USA, another for Japan and Korea, and another in NPUB30424.
  The executables are encrypted and were not decrypted. They probably contain the PS3's counterpart of the TU's code (guess: the disc version needs them for the DLC), which would only be a second source for it.

## Formats: what differs from the 360 (measured)

* Forges, objects, field order: the same, big-endian. The swap maps of the 360 (`data/objects.jsonl.xz`) fit every class except textures, meshes, and sounds, whose bodies differ in size.
* **CompiledMesh:** header word 5 is the size of an extra block between vertices and indices: the positions again, 8 bytes per vertex (1,287 of 2,217 meshes); header word 10
  counts it. A list of triangles is primitive type 5, on the 360 and the PC 4 (there 5 is a strip: the floor and the King's body were torn, seen in the game).
  Normals and tangents are in the PC's byte order. Positions, floats, bone indices, and weights are as on the 360.
* **Colours** are rotated by one byte: a b c d on the 360 is b c d a here. In meshes, CompiledMeshInstance, grass, EnvironmentMesh, and the baked colours of entities.
* **EnvironmentMesh** (one in the DLC): normals reversed, an extra block after the indices.
* **TextureMap:** 80-byte header, linear, no byte swap, up to 512 unused bytes at the end.
* The platform mark is 0x00240001 instead of 7776.
* **Ids** that the build generated differ: three blocks of 2^14 and about 12,300 single ones. `data/ps3_ids.json.xz` (made by `tools/research/ps3_ids.py`) translates them to the
  360's, so that the tables in `data/` apply. That saved games fit both sources follows from it, but was not tried.
* **Sounds:** the headers are the 360's, with other codecs. The numbers fit [vgmstream](https://github.com/vgmstream/vgmstream)'s table for this version of the sound format
  (0x001F0010 in `ubi_bao_config.c`, which names this game): 3 = Ubi IMA, 7 = ATRAC3, with frames of 0x60, 0x98, or 0xC0 bytes per channel. Measured against the 360's audio and, for main-game voices, the PC's own files:
  * 7 = ATRAC3 at 48 kHz, frames of 1,024 samples, 152 or 192 bytes per channel. ffmpeg decodes it upside down and 1,162 samples late, the same for every sound; the converter undoes both.
    The encoder's padding (at least 2,048 samples in all) is cut off, up to 21 ms of silence can remain at the end. Loops are decoded twice and the second round is kept.
  * 3 = Ubi IMA (`tools/ubi_ima.py`, layout as in vgmstream): the layered music 4779a9 and two others. Equal to the 360's audio up to its compression.
  * 2 (looks like PS-ADPCM, guess) occurs only in sounds that the PC game has.
  * Nearly everything is streamed, so 1,396 memory resources of the 360 are missing. Where the PC keeps a sound in memory, the converter adds the PC game's resource object.
  * The levels are the PC's already.

## State of the converter

`python tools/convert.py --dlc-dir DLC1_FOLDER` converts everything. `tools/ps3.py` turns an object into the 360's form, the rest is the 360's path; sounds are in `tools/audio.py`.

* Measured with `tools/research/ps3_check.py` against the converted 360 files: 20,579 objects are equal; all 2,217 meshes have the same triangles, draw groups, and bone tables;
  all 1,983 texture entries have the same size and fields. What is left is listed under "gaps".
* Sounds, measured against the converted 360 files: the same objects with the same links and header fields, apart from rate, sizes, and the four that are streamed instead of in memory.
  In 121 stream files (110 voices, all common ones, the music's layers) the start is within 6 ms, the level within 0.2 dB, and the length within 30 ms.
* Seen in the game (GOG, one run each, next to a run with the 360's files): the King's first fight and the Garden with its grass look the same with the PS3's objects and the 360's sounds.
  With the PS3's files alone: the opening and the King's first fight, which starts at the same time and opens the same stream files. **Nobody has listened to it yet.**
* **Three sounds are not in the PS3's DLC:** 44147a, 44147b, and 441481 (streams 44146b, 44146c, and 441472), the variants of one sound of the animation `hu_att_complex_clash_lose`
  (0.9 to 1.1 s), which only `Hunter_Addon` names: by its name the Hunter losing a clash. The 360's DLC contains them; on the PS3 they are only in the main game's
  `dataps3_streamedsounds.forge`. The main games of the PC and the 360 do not have them. They come from `sfx-gaps.zip` (`tools/sfx_gaps.py`); without it they are silent.
  They are the same recordings as the 360's, by comparing the waveforms; the tempo of 44147a and 441481 differs by about 0.5 %.
* The two whispers come from the 360 as before, from the same file.
* **Setup** takes the packages for Europe and the USA, or their files (`tools/ps3pkg.py`; `installer.md`). Tried from the checkout with the Europe package on a copy of the GOG game: all of Setup, installing again without the
  package, and the King's first fight with the files that it made. With the packed release only finding and listing the package. The shaders are the same file as from the 360's cache.
* The release's ffmpeg was built again with `atrac3` (2026-12-31). The 360's result is the same with the old and the new one, byte for byte. ATRAC3 decoded with it differs from the full ffmpeg by 1 at most.
* The three clash sounds were listened to (2026-12-31): the same as the 360's. The others were not.
* Played through to the credits on GOG (2026-12-31), with noclip and the cheats in places. The last stretch in the Ballroom, after the final fight, was only flown through and not played.
* `data/expected.json` has the hashes of both consoles' results (2027-01-01). The 360's were installed anew: only `DataPC_DLCWorld.forge` differs from before (the 13 levels); opening and the King's first fight run with them (GOG).
* **On a Steam Deck** (the user, 2027-01-01) Setup installed it from the PS3's package in 6 to 7 minutes and it works, so Proton's AES does too. On the developer's computer 99 s (read 11 s, compare 4 s, sounds 53 s, write 15 s,
  shaders 12 s), about the same as with the 360's package.
* Open: listening to the rest.

* **Checked after that (2026-12-31):** a saved game in each of areas 1 to 11 loaded with both consoles' files (GOG, 36 s each): same enemies, classes, and messages in the log, same picture, no crash. In the files: no object is
  missing, all DLC objects that the loader names exist, every streamed sound finds its file, and all 3,220 converted voices of the five languages have the 360's length (within 44 ms) and level (within 0.3 dB). Not covered:
  playing through, cutscenes after the opening, achievements.
* **Entry ids:** 11 entries of the forges (the nine `LocalizationPackage_*` and the unnamed one in `DLCWorld` and `lod_dlc`) have a generated id, which differs from the 360's like those of the objects. It is in
  the forge's index, in the entry's header (0x187), and, for the unnamed ones, in `GlobalMetaFile` (0x25B), from where the game loads that entry first. All three are translated (`convert_forge`). With only the objects
  translated the loader found no text, so there were no subtitles; with the index but not `GlobalMetaFile` the game waited forever while loading (both seen in the game). Subtitles seen in the opening (GOG).
* **Subtitles that differ:** the table from sounds to texts (e5298007) has 871 entries in both, but for 12 lines that were recorded more than once it names another recording. Among the sounds that the DLC contains, 47d9a6 ("I've got
  you.") and 47d934 ("In the hands of Ormazd.") have a subtitle only with the 360's files, 47dde9 ("Give me a hand here.") only with the PS3's. Left as each console has it. The English texts are the same;
  Italian differs in 15 lines, Spanish in 7, Japanese in 6, French in 2, German and Dutch in 1.

## Defects of the port found this way

* **13 new sounds had a wrong level** (measured, not listened to). The PC game's levels are partly 3 dB above the 360's, and `pc_level_raise` in `tools/audio.py` infers which.
  The PS3's levels are the PC's in 4,007 of 4,015 shared sounds, so they tell the level of new ones: the rule was right for 3,389 of 3,402 (counted per language).
  Corrected in `LEVEL_RAISE`. Twelve were 3 dB too quiet, one (47e190) 3 dB too loud:

| Sound | Used by |
|---|---|
| 477a01, 477a04, 477a07, 4779ae, 477a11 | opening, `Intro_desert_int` and `DLC_01_SCE_CIN_Intro` |
| 477a36 | end of the King's first fight, shape-shifter |
| 477a25 | swords grinding in a sprint clash |
| 477a58 | doors of the fights in 08 and 10 |
| 477a68 | jingle for a picked-up fresco |
| 45eeb6 | `DLC_05_CIN_Intro_5th_Power` |
| 477a75, 477a76 | won struggle and end of the last fight |
| 47e190 | `Spring Charge` |

* Nothing else: no defect in geometry, textures, animations, or logic data. This compares the data only, not the code that we ported.

## What the PS3 version could improve

* **Corrected translations** (measured): Italian 15 lines, Spanish 7, Japanese 6, French 2, German 1, Dutch 1; many are only commas or line breaks. Spanish 0x18a81 is cut short on
  the 360. English, Korean, and Czech are the same. Using them would be a deliberate difference from the 360.
* **Textures:** of 340 that the PC game has too, 320 are byte for byte the PC's on the PS3 and not on the 360. The difference cannot be seen: the median over all textures is 0.2 of 255, the worst 3.8.
* **Sound quality:** the PS3's voices have 48 kHz, the 360's 32 kHz. Whether that is audible was not judged.
* Code: not looked at. The executable is encrypted, and what the Epilogue needs is ported from the TU already.

## 360 against PS3: gaps in either (measured)

* Shaders: the 360 cache has 122 keys, the PS3 119, all among the 122.
* Sounds: 1,403 sound objects are only on the 360, mostly memory resources of sounds that the PS3 streams. Seven of them are not in the PC game (44146b, 44146c, 441472, 4779cb to 4779ce);
  the PS3 has 4779cb to 4779ce as streams. The two objects that only the PS3 has (4524b3, 469c6b) are in the PC game.
* The two whispers (473787, 473ccd) are missing in the PS3's DLC as well and only in its main game (English checked).
* Six grass entities have slightly different baked values, eight lists of what to load another order, and 12 lines with the same text as another one another voice number.
* No scene, level, enemy, or animation is only in one of them.
* The voices of the main game run 0.03 to 0.07 % off the PC's tempo on the 360, 2 to 3 ms at the end of a line (measured for five). Harmless, but a plain comparison of samples fails because of it.

## Would the PS3 have been the better start?

No (a judgement). Its files are easier: linear textures, the PC's normals and levels, and a sound codec that ffmpeg reads. But the files were the smaller part. The port rests on the code
of the TU and on traces of the recompiled 360 game, which gave the field widths and the behaviour to match. The PS3's executable is encrypted and part of its work is likely in SPU programs (guess).
As a second source it is worth more: it showed the 13 levels, which the 360 alone could not.

[ps3recomp](https://github.com/sp00nznet/ps3recomp) (only its README was read, December 2026) is the PS3's counterpart of rexglue. It says that it runs a recompiled game on Windows. It would need the
decrypted executable and work for this game, and does nothing for the files. Not worth it as long as the 360 build answers our questions.
