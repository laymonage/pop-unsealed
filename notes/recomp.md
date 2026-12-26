# The recompiled Xbox 360 game

The Epilogue's own code is in the 360 title update (TU, v0.0.1.6), not in the DLC package and not in the PC exe. `research/recomp/`
builds that game for Windows with the ReXGlue SDK (0.14.0). It is a research tool: it showed how the game reads
each byte of the DLC, and it is the reference for how the Epilogue should behave. **Neither players nor the PC loader need it.**
Addresses below are guest addresses of the updated `default.xex`, functions are named `sub_82XXXXXX`.

## Files and build

* `assets/base/`: the disc's files, with `default.xexp` and `LinkApp.xexp` of the TU next to the `.xex` files (the code generator applies them by
  itself). `assets/epilogue/`: the content of the DLC package. The 9 `Data360_*dlc*`/`DLCWorld*` forges are also (hard-linked) in `assets/base`.
* The game finds the DLC only as an unpacked folder: `<user_data_root>/0000000000000000/5553080C/00000002/Epilogue/` (title id 5553080C). We use
  `out/user` as the user folder.
* `tools\build_recomp.bat`. The code generator does not notice a changed `.xexp`: force it then, otherwise "No function registered at 82158550".
* The generated C++ (`research/recomp/generated/default`) carries the PowerPC instructions as comments, also vector code. It is the most readable form of the TU.

## Run

    out\build\recomp\win-amd64\Debug\recomp.exe --title.game_root=assets/base --user_data_root=out/user --log.level=debug

Logs: `logs/` next to the exe. The Epilogue is under Extras > Epilogue in the main menu. Known: closing the window with Alt+F4 ends in an error message;
unattended runs of about 108 s ended out of memory (XMA decoder).

`assets/base/scimitar.ini`, `[XENON] COMMANDLINE`, decides what starts. Disc version: `/world:POP0WORLD ... /mission:pop0_root /startupmenu:on`. Straight into the DLC:
`/world:DLCWorld ... /mission:DLC_Root /startupmenu:off /dlc_local`, together with `UNSEALED_AUTOSTART_DLC=1`. Without that variable it crashes in
sub_829F1088, because only the menu activates the DLC package (`research/recomp/src/dlc_boot.cpp`).

Without anybody at the controls: `UNSEALED_TEST_PAD="18:10,24:1000,28:1000,32:1000,36:1000,40:1000,44:1000"` (seconds:buttons, 10 = START, 1000 = A) goes from the title
picture to a new game of the Epilogue. In practice the start straight into the DLC was more reliable: with the disc's `scimitar.ini` the run of 2026-12-26 stayed in the menu.
`UNSEALED_TRACE_MOVERS=1` logs the movers of the traps and who starts a blob; the loader knows it too. Both are in `research/recomp/src/recomp_hooks.cpp`.

## Hooks

* Whole function: define `sub_82XXXXXX` in `research/recomp/src/` (the generated one is weak), the original is `__imp__sub_82XXXXXX`. Macros in the SDK's `rex/ppc/hook.h`:
  `REX_HOOK_RAW(sym)`, `REX_DETOUR(sym, Ret, (PPCContext& ctx, args...))`. A rebuild is enough, the code need not be generated again.
* Middle of a function: `REX_MIDASM_*` (`rex/ppc/midasm.h`); the generator scans that folder for them.
* All loads: `research/recomp/templates/codegen/pch_h.inja` replaces the SDK's template and includes `research/recomp/src/recomp_load_trace.h`.
* Guest address A is at host `base + A`, big-endian. memcpy and memset are recompiled guest code (memcpy = sub_82ADEF58).

## How the 360 reads an object (the PC does the same, see `pc_engine_map.md` section 2)

* sub_829B92B0 loads a forge entry; sub_829F6C88 reads the object table (loader+36 {id, size}[], loader+40 count); sub_82A10BC0 loops over the objects.
* sub_829F6B60 reads an object's header: class id, body size, name length, name, flag (+ extra block). The body follows.
* The serializer is at loader+2768, without a vtable: +12 buffer, +16 position, +20 end, +24 stream, +28 body size, +44 bytes left; the buffer has 0x8040
  bytes. sub_829E2AE0 refills it (moves the rest to the front), some helpers do so inline. All bytes come in through sub_829EA450(stream, dst, n),
  a copy of the decompressed chunk without a byte swap.
* sub_82A0E350(ser, Obj**): object id, class id, factory (registry 0x82DDD6A0, ClassDesc+104 = create), then `obj->vtable[2](obj, ser)` = Serialize, parent first.
* **Fields are read inline** (about 1,244 functions with lwz/lbz/ld/lhz), there are no typed read functions to hook. An `ld` is often a copy of two floats,
  not a 64-bit value. That is why every load had to be traced.
* Arrays and strings: sub_829E2B70(ser, dst, scalar size, components, count), the only helper that knows the width. sub_829F11A8: string (u32 length,
  bytes, NUL), sub_829F1218: wide string.
* Links: sub_82A0E418, sub_82A102B8, sub_82A10388 (u8: 0 inline, 1 external, 2 internal, 3 null); handles sub_82A10470; id fields sub_8217EDD8.
* Dynamic properties sub_82A138F0 describe themselves: name CRC, 64-bit type word (type = (w >> 48) & 0x3f), read by sub_82A105F8.
* ClassDesc (static): +32 name, +36 parent class id, +40 class id (CRC32 of the name), +44 instance size, +104 create function.

## From a trace to data/

Only needed if the converter's data has to be made again. The results are committed.

1. `UNSEALED_TRACE=file` records all loads of the deserializer (`research/recomp/src/serial_trace.cpp`), `UNSEALED_LOAD_DLC_ENTRIES=all` makes the game load every DLC entry
   (`research/recomp/src/dlc_entries.cpp`). Two traces, 2 GB, cover all 34,841 DLC objects. `UNSEALED_TRACE_LIGHT=1` records only the extents of nested objects.
2. `tools/research/swapinfer.py --out out/traces/swapmap.json`: field widths from pairs of PC and 360 objects, for loads that are wider than the field.
3. `tools/research/tracemap.py TRACE... --out-dir out/traces/o_all --swapmap ...`, `tools/research/idfields.py TRACE...`, `tools/research/nestmap.py LIGHT_TRACE...`
4. `tools/objindex.py` once per PC build, `tools/research/x360classes.py` on both images (below, to `out/x360/classes_{disc,tu}.json`),
   `tools/research/pcdump.py out/pcexe/pop_dump.exe` and `tools/research/pcclasses.py`.
5. `tools/gen_port_data.py STEAM_DIR GOG_DIR`

## Images for static analysis

* `python tools/research/xex.py assets/base/default.xex out/x360/disc.pe` and the same with `--patch assets/base/default.xexp` to `out/x360/tu.pe`. These are memory images: file
  offset = address - 0x82000000. Needs `tools\native\build.bat SDK_FOLDER`.
* `tools/research/x360diff.py`: of 41,078 TU functions 1,652 are new (336 KB) and about 800 changed against the disc. `x360refs.py` adds strings, `x360xref.py` finds references,
  `x360dis.py`, `x360lift.py`, `x360vt.py` disassemble, lift to pseudo-C and list vtables.
  `x360match.py` pairs the functions of disc and TU by what they refer to; `tu_account.py show ADDR` tells what is known about a TU function (`data/tu_functions.tsv`).
* New in the TU: 40 classes (the `DLC*Addon` family, DLCWorldComponent, DuelPackAddon, EnemySpawnEvent, achievements, ...). 27 classes changed their size in memory
  (ObjectBehavior 136 -> 144, BhvNPC, BhvNPCactor, GoDuelData, ContentManager 24 -> 892, ContentPackage 80 -> 512, ...), so the TU changed game code in place. The PC exe is
  from the time of the disc and has none of it, except that PopGameplaySettings and BhvTremor already match the TU.
