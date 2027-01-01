# PC engine map (PrinceOfPersia_Launcher.exe, 32-bit, base 0x400000)

All addresses are VAs. Source: decrypted dump `out/pcexe/pop_dump.exe` (file offset = RVA), plus the
on-disk exe for static .data initial values. Helper: `tools/research/pcre.py` (disasm/xref/callers/strings);
live test: `tools/pctest.py`. "Static" = read from disassembly. "Live" = seen in the running game
(ReadProcessMemory) or a crash report. "Inferred" = not checked directly.

## Calling conventions seen
MSVC 2005/2008. `thiscall` (ecx = this, callee pops the stack args). Engine arrays are `{T* data; u32 packed}`
where `packed & 0x3fff` = count and `(packed >> 14) & 0x3fff` = capacity. std::string (MSVC9) is 0x1c bytes:
+4 = buffer or pointer, +0x14 = size, +0x18 = capacity (heap pointer if cap >= 0x10).

## 1. Class registry

* **ClassManager singleton: `0xE48380`** (static .data object).
  * +0x08 `{u32 classId; ClassDesc* desc}[]` data pointer, +0x0C packed count (live: **2352** classes).
    The array is kept **sorted by classId**: lookup `0x8DBD80` (thiscall on 0xE48388: find(id, &desc, &index))
    uses lower_bound `0x4F8E30`.
  * +0x10 is a second array (filled by `0x505E90`, registers groups of extra types).
* **`ClassManager::RegisterClass(ClassDesc*)` = `0x50A2B0`** (thiscall, ecx=0xE48380, 1 arg, `ret 4`).
  It appends {desc+0x28, desc} to the map with `0x502490` (push_back only, no sort), sets desc+0x60 = index,
  and walks the field array (0x20 bytes per field, count = u16 at desc+4).
  It has 2352 direct callers. Each caller is a tiny stub `mov eax,[ptrToDesc]; push eax; mov ecx,0xE48380; call 0x50A2B0`.
* Startup order: `0x402380` (app init) -> `0x4072C0` -> Engine::Init `0x898CF0` -> **RegisterClasses `0x855400`**:
  * calls the group registrars `0x50DD90` (`::Engine::Init::RegisterSystemClasses`), `0x850F60`, `0x851350`,
    `0x494010` (graphics), and `0xAC1BC0`;
  * then runs a callback list (its arg+4: 16-byte entries, calls `entry->fn(+0xC)(entry, entry->arg(+8))`);
  * then **`ClassManager::Validate` `0x50F0B0`** (call site **`0x855477`**, `mov ecx,0xE48380`).
    Validate starts with `0x50DCA0` on the map at 0xE48388. That function is *probably* the sort (inferred).
    Validate also resolves parent pointers and fills the runtime fields below (static data vs live dump).
  * All of this runs **before** any forge is mounted (forges are mounted later at `0x40262E`).
* **ClassDesc layout** (0x80 bytes, **statically initialized in .data**; no code writes the name/ID). It was
  checked against BigFileStatistics `0xE45B98` and TextureMap `0xE391C8`:

| off | static value (TextureMap) | meaning |
|---|---|---|
| +00 | 0xE38F28 | FieldDesc* fields (0x20 bytes each, contiguous, located right before the desc) |
| +04 | 0x15 | field count (read as u16) |
| +08/+0C | 0xE2D408, 1 | aux type array + count (here the enum "TextureFlags") |
| +10/+14 | 0,0 | aux array + count |
| +18/+1C | 0xE2D418, 1 | aux array + count |
| +20 | 0xD2BEDC "TextureMap" | char* name |
| +24 | 0x1FE50BE1 = crc("TextureBase") | parent classId (BigFileStatistics: 1, meaning no parent?) |
| +28 | 0xA2B7E917 = crc("TextureMap") | classId |
| +2C | 0x64 | sizeof(object) |
| +30 | 0x20 static, 0x821 at runtime | flags |
| +34 | 0 | |
| +38 | 0xFFFFFFFF | |
| +3C..+5C | 0 static | runtime: +3C = copy of fields ptr, +40 = **parent ClassDesc*** (TextureBase 0xE38B38), +50..+5C = hashes |
| +60 | runtime | registration index |
| +64 | 0x7FFF7FFF static | runtime: u16 pair (index range for IsA? inferred) |
| +68 | 0x44AC30 | **create fn**: `cdecl Obj* create(u32 objId, void* mem)` |
| +6C..+78 | 0 | optional callbacks (BigFileStatistics: +74=0x503260, +78=0x4F3790; unknown) |
| +7C | 4 | alignment (u8); CreateObject passes it to the allocator |

* FieldDesc (0x20 bytes, partly decoded): +0 flags, +4 crc(field name), +8 crc(type/class name) for
  enum/object fields, +0xC type word (type = `(w>>16)&0x3F`, element type `(w>>23)&0x3F` for
  container types 0x17/0x18/0x1E), +0x10 ordering/offset word, +0x18 accessor fn for some fields.
* Create fn example, TextureMap `0x44AC30`: if mem==NULL, allocate 0x64 bytes (align 4) with `0x522AC0`,
  then `0x445D70(p, objMgr, objId)`. That registers the object with the **object manager `[0xF0E864]`**
  (`0x53D1B0(obj, objId, classId, 0)`) and runs the constructor `0x42F910`, which sets vtable `0xD30C58`.
  **Serialize = vtable slot 2 (+8)**, `thiscall Serialize(Serializer*)`.
* Registration example: `0x4244A0: mov eax,[0xE2D424]; push eax; mov ecx,0xE48380; call 0x50A2B0`.
  It is called from `0x494866` inside the graphics group `0x494010`.
* **Plan for 12 new classes**: build 12 ClassDesc (0x80 bytes, laid out like the static ones: fields,
  name, parent id, id, size, flags 0x20, +38=-1, +64=0x7FFF7FFF, create, align) plus FieldDesc arrays.
  Redirect the `call 0x50F0B0` at **0x855477** to a stub that runs `RegisterClass(0xE48380, desc)` 12 times and
  then jumps to 0x50F0B0. This way Validate sorts the map and links the parents (sorting is inferred).
  If you register later instead, you have to insert into the sorted map yourself.

## 2. Object deserialization

* **ReadObject `0x515B50`** (thiscall, ecx = Serializer, arg = `Obj** out`), the same as 360 `sub_82A0E350`:
  1. reads u32 objId and u32 classId (`0x40C070` = read u32);
  2. if `*out == NULL`: when `ser+4` (ClassManager*) is set, call **`CreateObject 0x509C50`**
     (thiscall on ClassManager: `(classId, objId)`); otherwise call `[0xF0E864]->0x536A90(classId, objId, 0)`;
  3. `0xE483B0->0x5137B0(objId, obj, 0)` registers the loaded object;
  4. `obj->vtbl[2](ser)` = Serialize.
* `CreateObject 0x509C50`: looks up classId in the map. If objMgr `0x534F20(objId)` already has the object, it
  returns that object. Otherwise, when a desc exists, it allocates `(desc+0x2C size, desc+0x7C align)` with
  `0x4E9D70` and returns `desc->create(objId, mem)`. **If there is no desc, it returns NULL.**
* Link/ref reader `0x517640` (u8 tag 0..3 with a jump table at 0x5176D0, like the 360 one). Its sibling
  `0x5176E0` is another ReadObject variant (calls CreateObject at 0x517718).
* Forge entry loader `0x519EA0` (called from 0x52649A): reads the entry header with `0x5017B0`. The
  serializer is at **loader+0xAD0** (same as 360 loader+2768). It then calls ReadObject directly.
  **There is no class check and no skip by bodySize.**
* **Unknown classId = crash** (static analysis and live run). CreateObject returns NULL, the result is stored,
  and then `mov ecx,[ebx]; mov edx,[ecx]` dereferences NULL: AV at **0x515BD3** (ReadObject) or
  **0x51777D** (variant). Live: launching with the DLC forge gave WER `c0000005` at offset **0x11777D**
  (= 0x51777D), 4 s after start. This happened while `PC_DLCWorld` was being mounted (see 3).

## 3. Forges

* **BigFile manager = `[0xF3335C]`** (heap object, vtable `0xD3BA88`). Open-forge list: entries pointer at
  **mgr+0xA0**, packed count at **+0xA4**, lock at +0xA8. Each entry points to a struct whose +0 is
  `char* name` (live: names like `PC`, `PC_lod`, `PC_POP0WORLD`).
  * vtbl+0x38 `0x4F4EC0` **ForgeAvailable(name)**: returns true if the name is in the list, else checks that
    the file `"%sData%s.forge"` exists (prefix `0xF33534` is empty).
  * vtbl+0x3C `0x518FF0` **OpenForge(name, u8, u8, u32* handle, u32, u32)** (`ret 0x18`). It builds
    `"Data%s.forge"`, so the **name is the file name without the "Data" prefix and without ".forge"**
    (`"PC_lod"` gives DataPC_lod.forge).
  * Wrapper `MountForge 0x523E20(name, isMain, a, b)`. The main handle is at `0xE46938`.
  * Platform string: `0x5202A0` returns "PC" (at 0xD29D6C).
* Mount sequence in `0x402380`:
  * `0x406D70` mounts "PC" (DataPC.forge).
  * `0x892F00` (called at 0x40262E) runs:
    * **`0x88C6D0` auto-mount**: globs `"game:" + "*PC*.forge"` (cwd = exe dir) and opens **every match**
      as `OpenForge(filename minus "Data" and ".forge")`. The exclusion list at **0xE8EC74** skips
      `*_Dep.* *_Ext.* *_lod.* *_CompiledResourceCache.* *_Streamed* *_HC.* *_RC.* *_LR.* *_OB.* *_DE.* *_JCT.* *_Default.*`.
      After opening a forge it immediately loads that forge's root object (vtbl+0x68/+0x6C, then `0x520250`),
      so mounting already deserializes objects.
    * `0x95C3A0` mounts `"PC"+"_lod"`.
    * Region forges are mounted by `0x915C30` as `"PC%s"` + `"_%s"`(region name from `[0xF0E868]->0x96AE00`)
      (PC_HC, PC_RC, ...).
* Live baseline forge list: `PC, PC_lod, PC_POP0WORLD, PC_Default, PC_HC, PC_LR, PC_OB, PC_RC, PC_DE, PC_JCT`.
  **The `_Ext` forges (DataPC_Ext, DataPC_POP0WORLD_Ext) are never opened.**
* **World name to forge**: no name mapping exists. The world forge only needs to match `*PC*.forge` and not be
  excluded; `/world:X` is then resolved **by object name** (see 4). So `DataPC_DLCWorld.forge` is
  auto-mounted as `PC_DLCWorld` (live). `DataPC_lod_dlc.forge` does **not** match `*_lod.*`, so the glob
  would also mount it as a normal forge `PC_lod_dlc` (inferred: the crash happened first).
  `DataPC_DLCWorld_Ext.forge` is excluded and nothing else opens it.
* Streamed sounds use a separate system: `0xAC7610` builds `"DataPC_StreamedSounds%s.forge"` with the
  language code, and `0xAC7B40` gives "DataPC_StreamedSounds.forge" / "...1.forge". Stream manager
  `[0xF954F8]` (ctor `0xAC8AD0`): +0 BigFile*[3], +0xC file[3]; slot 0 = common, 2 = language, 1 (…1.forge) is
  never opened. `0xAC7880` thiscall(slots, slot, path) opens one. Open by name `0xCDE730`: id = hex tail of
  "<Language>_BAO_0x<id>", localized = first 3 letters equal the language code -> slot 2, else slot [mgr+0x8C].
  Lookup is **by id** only: `0x509BD0` cdecl(bf, id, u64* off, u32* size) from `0xAC8740` (request; slot in ebp
  -> request+4) and `0xAC7500` (exists). Read `0xAC84A0` takes the file as [mgr+0xC+request.slot*4]; otherwise the
  slot is only compared for equality. src/dlc/streams.cpp opens the `_dlc` forges as extra slots 3/4 (see there).

## 4. Command line / scimitar.ini

* `0x402380` (called from WinMain `0x4027C0`; CRT calls WinMain at 0xB0764F):
  1. GetModuleFileNameA, then **SetCurrentDirectoryA(exe dir)**;
  2. parses the default `"/world:POP0WORLD /fast /shadows:on /lightmode:normal /fardist:1500 /noconsole /bink:on /mission:pop0_root /startupmenu:on /localbigfile"`, then `/fullScreen:on`, then `/log:off`. Parser = `0x406CB0`; switch table built by `0x4055E0`;
  3. **only if lpCmdLine is empty**, loads `scimitar.ini` from the cwd (= exe dir) with the ini class
     `0x512140`/`0x515DA0` (supports `;#` comments and `[sections]`). It reads **section `[PC]`, key `COMMANDLINE`**
     (`0x504A00`) and parses the value. A real command line **replaces** the ini read entirely.
     Live: `[PC]` + `COMMANDLINE=/world:DLCWorld /mission:DLC_Root` gave settings world0="DLCWorld",
     mission="DLC_Root".
* Settings object = **`[0xF0E824]`**. Worlds: count at +0x798, entries at +0x79C, 10 entries max, 0x208 bytes each
  `{char world[0x100]; char area[0x100]; u32 id; u8 first}`. Mission char[0x100] at **+0x450E**,
  missiontemproot at +0x460E, testmission at +0x470E/+0x480E.
* Handlers: `/world` `0x404330` (comma-separated list), `/worldarea` `0x404690`, `/mission` `0x4046F0`,
  `/missiontemproot` `0x404750`.
* Consumers: **LoadWorlds `0x407150(settings, …)`** (called at 0x4026BE) and **missions `0x4070A0`** -> `0x406EE0`.
  A name starting with `"0x"` is parsed as a hex object id (`0x520480`). Otherwise it is looked up by name with
  `WorldManager [0xF0E868]->0x96AD80(name)`. The result then goes through `0xE483B0->0x513BC0` and `0x520250` (load).
* All switches (from `0x4055E0`): nosound soundengine autoprofile autoprofileworst maxthread dataservice
  localbigfile sync syncsound revert importforge world worldarea neardist fardist fixedfov postfx shadows
  noindirectlight transparency lightmode msaa skipmips useptcoptim gfxassert fast language soundsystemdebug
  nosoundchangelistprotection darespy consoleout noscimitaroutput quit startanvil loadondemand walkthrough
  walkthroughloading walkthroughsmoketest startpos loadingrange nochangeworld missions mission
  missiontemproot testmission testmissiontemproot invertcamerahorizontalaxis invertcameraverticalaxis
  noconsole logtime sanitycheck profilerout heartbeat memlog memtypestats memworldstats memtag memdebug
  memdebugfreequeuesize memdebugfreequeuemaxalloc memall meminfodump memgeartracker memgearstats
  memvalidate defaultallocator customphysmemalloc gpuprofiler smallFakeEntitiesActivationRange
  ps3floodmeminfo turbodebug testvideo DynamicMip0MemoryBudget nodiskcaching flushdiskcache
  usesharedobjects startupmenu help h ?  (also used in the defaults: fullScreen log bink).
  The pairing of names to handlers in the table is not fully reliable, because the compiler interleaves the code.

## 5. Startup hook

* The on-disk exe has an **intact original import directory** (IMAGE_DIRECTORY_ENTRY_IMPORT 0x9FC534 in both
  the on-disk exe and the dump; IAT 0xD25000..0xD254C4). The OS loader loads all 19 DLLs, including
  **EAX.DLL (only ordinal #6 = EAXDirectSoundCreate8)** and binkw32.dll (15 imports).
  The game-dir eax.dll exports 7 symbols, which makes it the easiest proxy (forward all 7).
  The TLS directory has no callbacks (the list starts with 0). The entry point 0xD022ED is in the `.bind`
  stub; the **OEP is 0xB076BD** (`call __security_init_cookie 0xB17A78; jmp __tmainCRTStartup 0xB074DD`).
* **Recommended hook: IAT slot `0xD25138` = KERNEL32!GetCommandLineA.** It has a single reference in .text
  (CRT `0xB075EA`), runs once after the stub has decrypted .text and jumped to the OEP, and runs before
  `_cinit`/static constructors, WinMain, and RegisterClasses. The `.bind` stub only references the
  TlsAlloc/TlsFree/TlsGetValue/InitializeCriticalSectionAndSpinCount/LeaveCriticalSection/DeleteCriticalSection
  IAT slots (byte scan), so it does not use this slot.
  In DllMain: VirtualProtect the slot, store your thunk. In the thunk: restore the slot, patch the engine
  (e.g. the call at 0x855477, forge mounting), then return the real GetCommandLineA().
  Alternatives: GetSystemTimeAsFileTime `0xD25274` (first IAT call after the OEP, in security_init_cookie, but it
  has other users) or CreateMutexA `0xD25050` (first call in WinMain).
  *Not verified at runtime that the stub leaves the IAT alone; the reasoning is the intact import dir plus the
  live IAT in the dump.*

## Live experiment (2026-12-13)

`tools/pctest.py dlc`: hard-linked DataPC_DLCWorld.forge, DataPC_DLCWorld_Ext.forge and DataPC_lod_dlc.forge,
added scimitar.ini, launched with SteamAppId=19980. At 2 s the forge list was `[PC, PC_DLCWorld]`, with
world=DLCWorld and mission=DLC_Root. At 4 s it **crashed: c0000005 at 0x51777D** (NULL object from
CreateObject for an unregistered classId) while loading PC_DLCWorld's root object during auto-mount. All added
files were removed afterwards. The baseline run (no extra files) did not crash in 30 s.

## 7. Localization, subtitles, save names (Steam VAs; GOG: see src/core/sigs_generated.h)

* **LocalizationManager** (class 0x4a70de43, singleton `[0xF38280]`, ctor 0x9A9980, vtbl 0xD8A6A0): +0x10 = Handle to the
  *current* LocalizationPackage (handle: +0 object, +8 flags, bit 0x10000000 = loaded); +8 = array of SuppPackagesHandle
  {u32 language, Handle package} (13 entries, one per language; `0x99FAA0` is the element reader).
  **`GetString` 0x9914B0** thiscall(mgr, id, std::wstring* out): binary search by id (`0x966050` stdcall(pkg, id) -> index or -1,
  elements at pkg+0xC are pointers to LocalizedString {u32 id, wchar* text at +4}, sorted by id) then `0x4F8390` assigns
  the text. A miss leaves `out` untouched. LocalizationPackage: +8 = language enum (English = 1), +0xC = the array.
* **Subtitles**: `0x7C5A60(soundId, ...)` asks the **ExtraOasisInfoManager** (class 0x3807CDAB, singleton `[0xF3827C]`) for the
  subtitle string id of a dialogue sound: **`0x7EB500` thiscall(mgr, soundId, u32* stringId, u8* flag, u32* kind)**, defaults
  -1 / 0 / 6, entries at mgr+8 (pointers to {u32 stringId, u32 soundId, u32 kind, u8 flag}, sorted by sound id). Only when it
  returns a string id does it call GetString and show the text. The base table has no entry for the DLC dialogue sounds.
* **360 title update**: `DLCLocalizationAddon` (SuppPackagesHandle array, DLC packages: ids 100000+, not sorted!) and
  `DLCExtraOasisInfoAddon` (ExtraOasisInfo array) are merged into those two managers when the DLC world loads
  (TU 0x82441DB8 / 0x82441E98 append the package strings to the manager package and re-sort).
  On PC both addons are opaque blobs that nothing loads (they are only referenced from the DLCWorldComponent blob).
* **Area / save names**: the UI string table (MagmaMgbFile objects in DataPC.forge "Game Bootstrap": {crc32 hash, wstring}
  pairs, e.g. crc("TL") = "Temple") is looked up with **`NameMapFind` 0x4E94A0** thiscall([0xF0E83C], u32 key[2] =
  {0xBD56F760, crc32(UPPER(code))}) -> entry (+8 std::wstring, +0x24 hash) or NULL. The area code comes from a switch over
  the area id (TU 0x82659E58: 0x60AE0015.. -> "X01".."X0B", default "X00"). Save names (0x8F8E10) use
  `L"NAME_ERROR"` on NULL; `src/ui/loc.cpp` answers the X00..X0B keys with a clone of a live entry.
* The DLL (`src/ui/loc.cpp`, `forgeread.cpp`) reads the DLC package of the game's language from DataPC_lod_dlc.forge and
  the dialogue table (object 0xE5298007 of the DLCWorld entry) straight from the forges, and answers the lookups that
  miss in the base tables.

## Game selection, world reset, saves (2026-12-22)
Steam VAs. 0x8462E0 requests a world reset (bit 0x10 of [0xF38694]+0xE0; done in the frame tick at 0x896EAB, which calls 0x892FB0). 0x406EE0 starts the
mission of a mission slot (RequestLoad 0x516810, SetMission 0xA88F30). 0x407150 LoadWorlds(settings): +0x798 number of worlds, entries of 0x208 bytes from
+0x79C {name[0x200], id, default}. Save device (vtable 0xD7D9CC): 0x8EF0A0 list, 0x8EF270 write, 0x8E3800 delete, +4/+8 list (0x21C bytes per entry, path
at +8), +0x68 state (0 idle). See `menu.md`.

## Steam, GOG, and Ubisoft Connect builds

* Steam: `PrinceOfPersia_Launcher.exe`, built 2008-11-18 (time stamp 492309b0), .text encrypted by SteamStub until it runs. `tools/research/pcdump.py` starts the game for about 20 s and
  writes the decrypted image (SteamAppId=19980 in the environment avoids the restart through the Ubisoft launcher).
* GOG: `Prince of Persia.exe`, built 2008-11-12 (491b2932), not encrypted. The `PrinceOfPersia_Launcher.exe` there is only a launcher.
* Ubisoft Connect (product 277): `Prince of Persia.exe`, Steam's build without the encryption. Compared byte by byte (2026-12-31): `.text` is the same as in the decrypted Steam image, all other sections of
  the game and all of its forges are the same as Steam's files. New is only the section `.nidata`, which imports `uplay32.dll`. So Steam's addresses hold, and the log says `build=steam`.
  `uplay32.dll` hooks the exe's entry point and calls UPLAY_Start before the game's own start code, so before the loader does its work (read in code). A game that Connect did not start ends there, and
  Connect starts it again, without arguments and without the Ubisoft launcher (seen in the logs).
  Seen in the game (2026-12-31, windowed): the Epilogue's opening, twice, exit code 0. Setup's installation of the Epilogue there works (tried by the user, all files in place afterwards). **Not tested:** a fight, saving, a start without internet, Connect's overlay, Linux.
* Retail (one copy, exes sent by a player, 2027-01-01): `Prince of Persia.exe` (valid signature of Ubisoft) and `PrinceOfPersia_Launcher.exe` are the same files as GOG's, so the log says `build=gog`. Setup does not
  find its folder by itself. **Not checked:** the mod in a retail installation, its forges, other retail versions.
* Steam and GOG have the same section layout, but the code is at other addresses. The loader finds everything by byte patterns that match exactly once in both (`tools/pcsig.py` ->
  `src/core/sigs_generated.h`; `--update NAME` adds one quickly). Addresses in the notes are Steam's unless marked.

## Findings behind the loader (details in the comments of the named file)

* Auto-mount only looks into each forge and closes it again. The world load opens it by the world's name from the WorldManager's list, so DLCWorld has to be added there first (`dlcworld.cpp`).
* Whatever the engine frees later must come from its own allocator (`String_Alloc`): a string of the DLL in the world list crashed on every quit.
* A mission starts only through the front end. `/world` + `/mission` alone never start one, in the main game neither.
* The LOD system reads everything from PC_lod. Reads of DLC-only entries have to go to PC_lod_dlc, both the queued read and LoadEntry's handle; changing only one unbalances
  the reference counts.
* The classes that only the TU has are registered with the constructor of their nearest PC ancestor and a copied vtable (`classes.cpp`). For an abstract parent the smallest
  concrete child stands in.
* The Ubisoft launcher passes arguments, and then the game ignores `scimitar.ini`; `main.cpp` appends the ini's command line.
