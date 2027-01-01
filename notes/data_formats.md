# Data formats, Xbox 360 -> PC

Rules used by `tools/convert.py`, checked against main-game objects that exist on both platforms. The details are in the docstrings: `forge.py`, `datafile.py`,
`lzo2a.py` (containers), `convert.py` (objects), `x360tex.py` (textures), `audio.py` (sounds), `shaders.py` (shader cache). This file has the overview and what is
not written there.

* **Same on both:** object ids (with the exceptions below), class ids (CRC32 of the class name), field order. Converting is mostly swapping bytes field by field,
  so all depends on knowing each field's width: `data/objects.jsonl.xz`, made from traces (`recomp.md`).
* **Object:** u32 class, u32 body size, u32 name length, name, u8 flag (1 = an extra block follows, only animations), body (u32 id, u32 class, fields). Some 64-bit values are two
  big-endian words, low word first: swap 4 + 4.
* **Forge:** index and name table are little-endian on both. Sizes there exclude the 0x1B8 bytes of the FILEDATA header, which has the size again at 0x18B. Chunk checksum =
  Adler-32 that starts with a = 0. The PC accepts stored chunks (size = compressed size), so no LZO compressor is needed.
* **Ids that differ:** SoundBao (pair by the name BAO_0x...), entries of POP0WORLD (MissionLU), some LocalizationPackages, class d82a1c4b. The DLC contains copies of main-game sounds with
  360 ids. Never look for ids by value alone: 0x43960000 is also the float 300.0. sub_8217EDD8 reads only ids and was never wrong in about 30 classes.
* **TextureMap:** u32[17], u8[3], u32 0, u32 13237fe9 (CompiledTextureMap), u32 n, blob, u32[15]. The blob has an 84-byte header (fetch constant in words 8-13) and tiled
  texels. Faces of a cube map come one after the other on PC. Both platforms compressed the originals separately, so compare decoded pictures, not bytes.
* **Platform mark 7776 -> 32** after compiled data: textures, meshes, grass.
* **CompiledMeshInstance** (4368101b, in an Entity): u32 3, flags, n, n, then n bytes, all u32.
* **CompiledMesh** (fc9e1595, in a Mesh): u32[11] = 4, stride, vertex bytes, index bytes, 0, 0, 32-bit indices?, vertex format, nA, nB, ?. Format 1: 40 bytes = 8 u32 + 8 bytes; format 3: 28 =
  4 u16 + 5 u32; format 9: 12 = 4 u16 + u32. Then (nA + nB) * u32[6], nA records {u8 3, u8, u8 n, u8, u8, u16, n bytes}, the rest is unused memory. 381 of 391 pairs are
  identical. u32[6] = 4, first vertex, vertex count, first index, triangles, ?: the PC gives the range to D3D9. Where the 360's first vertex is too low (135 A groups of the main game), the PC has the group's
  lowest index; `vertex_ranges` does the same. The B groups are wrong on both.
* **CompiledGrassPattern** (2e8a24b5): u32 1, n, d, 12, 4nd, 4nd, n vertices of d u32.
* **CompiledGrassInstance** (f3b66e22): u32 2, records, bytes; per record a 112-byte header (+16 index bytes), 12-byte vertices {u32, f16, f16, colour}, u16 indices. The 360 draws quads, the PC
  triangles (q3,q1,q2,q3,q0,q1), so the blob grows.
* **Compiled data that the trace saw as thousands of small reads** stays big-endian if nobody looks (goo in the Hammam, grass in the Garden: black square, crash): `convert_split_blobs`.
* **Sounds:** a DLC copy of a main-game sound takes the PC's data, with 13 values that the DLC changed (`data/tables.json`). Other sounds: XMA1 -> PCM (in memory) or Ogg Vorbis (streamed). The PC has 99 % of the
  voice lines 3 dB louder than the 360 (`pc_level_raise`).
  Header +0x50 / +0x54 / +0x58: stream file, start in memory, compressed; they follow from where the PC has the data. +0x98 (0 or 7, meaning not known) is the same on both in all 36,902 pairs.
* **The converted forges are the same for Steam and GOG,** although their own forges differ in places (about 5-10 % of the objects sampled).
* **Classes that the PC exe does not know** get a length prefix (`--wrap-absent`), so that the loader can keep them as a blob. Their layouts: `dlc_class_serialize.md`.
* **Re-encoding is repeatable:** 500 of 500 sounds came out byte-identical with the same ffmpeg on the same PC. Another processor was not tried.

## Two whispers that only the 360 has

473787 and 473ccd are 2 of the 20 random whispers after the King's last arena. The DLC refers to them, but their files are only among the streams of the 360 **main game**: it has 3,009 stream files
(593 per language, 44 without language) that neither PC build has; the PC has none that the 360 lacks. No sound header of the 360 main game uses the two, so there they are leftovers that nothing
plays. 2,708 of the other 3,007 are in use on the 360; the PC has headers for those, but no separate file. They are short (median 1.3 s, 95 % under 2.4 s). How the PC build decided what to
leave out is not known. The converter takes the two from `out/build/sfx-gaps.zip`
(10 stream files as they are on the 360, 2 in each of 5 languages, 0.3 MB) or writes silence of the same length. `tools/sfx_gaps.py` makes that file from the main games' files or downloads it.
It also has three sounds that only the PS3's Epilogue lacks (`ps3.md`).
