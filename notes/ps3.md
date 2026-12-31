# The PS3 version of the Epilogue

What the PS3's files look like against the Xbox 360's, how the converter reads them, and what the comparison says about the port. Work in progress on branch `ps3-dlc`.
Each statement says how it was checked: *measured* (a script compared the files), *read*, *seen in the game*, or *guess*.

## The packages (measured)

* The Europe (BLES00389) and USA (BLUS30214) packages have byte-identical `USRDIR/dlc1` files: the same nine forges as the 360 and `ekshadersps3compress_dlc.bin`.
* Only the PKG's own encryption is on them. `dlc1key.edat` is the one file with a licence; nothing in the forges needs it.
* The PS3 game's digital version (NPUB30424) contains a `dlc1` folder too, of the same sizes but another build (other hashes). Not supported.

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
* **Sounds:** codec 7 = ATRAC3 (152 bytes per 1,024 samples and channel); a few have codec 2 or 3. ffmpeg decoded 39 of 40 to the exact length; the other starts in its memory resource.

## State of the converter

`python tools/convert.py --dlc-dir DLC1_FOLDER --no-audio` converts everything but the sounds. `tools/ps3.py` turns an object into the 360's form, the rest is the 360's path.

* Measured with `tools/research/ps3_check.py` against the converted 360 files: 20,579 objects are equal; all 2,217 meshes have the same triangles, draw groups, and bone tables;
  all 1,983 texture entries have the same size and fields. What is left is listed under "gaps".
* Seen in the game (GOG, one run each, next to a run with the 360's files): the King's first fight and the Garden with its grass look the same. These runs had the PS3's objects,
  meshes, and textures, but the 360's sounds. Nothing else was looked at.
* Open: sounds (ATRAC3 to the PC's formats, about 1,400 memory resources that the PS3 streams instead, layered music), Setup, a full play-through.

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
* Sound quality of ATRAC3 against XMA: not compared.
* Code: not looked at. The executable is encrypted, and what the Epilogue needs is ported from the TU already.

## 360 against PS3: gaps in either (measured)

* Shaders: the 360 cache has 122 keys, the PS3 119, all among the 122.
* Sounds: 1,403 sound objects are only on the 360, mostly memory resources of sounds that the PS3 streams. Seven of them are not in the PC game (44146b, 44146c, 441472, 4779cb to 4779ce);
  the PS3 has 4779cb to 4779ce as streams. The two objects that only the PS3 has (4524b3, 469c6b) are in the PC game.
* The two whispers (473787, 473ccd) are missing in the PS3's DLC as well and only in its main game (English checked).
* Six grass entities have slightly different baked values, eight lists of what to load another order, and 12 lines with the same text as another one another voice number.
* No scene, level, enemy, or animation is only in one of them.

## Would the PS3 have been the better start?

No (a judgement). Its files are easier: linear textures, the PC's normals and levels, and a sound codec that ffmpeg reads. But the files were the smaller part. The port rests on the code
of the TU and on traces of the recompiled 360 game, which gave the field widths and the behaviour to match. The PS3's executable is encrypted and part of its work is likely in SPU programs (guess).
As a second source it is worth more: it showed the 13 levels, which the 360 alone could not.

[ps3recomp](https://github.com/sp00nznet/ps3recomp) (only its README was read, December 2026) is the PS3's counterpart of rexglue. It says that it runs a recompiled game on Windows. It would need the
decrypted executable and work for this game, and does nothing for the files. Not worth it as long as the 360 build answers our questions.
