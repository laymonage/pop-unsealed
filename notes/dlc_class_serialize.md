# DLC classes missing from the PC exe: exact Serialize spec (360 title update)

Source: `out/x360/tu.pe` (TU image). All integers big-endian in the 360 forge; a PC port reads little-endian
(byte-swap every u32/u64 and every bulk-array element). Verified by `tools/research/dlcspec.py` (hand spec) and
`tools/research/dlcspec.py --emu` (runs the TU's own PPC code via `tools/research/ppcemu.py` / `tools/research/dlcemu.py`): all 26 DLC
objects of these classes in `Data360_DLCWorld.forge` consume exactly their body length.

Body layout: `u32 objId, u32 classId` (consumed by ReadObject) then the class Serialize. Offsets below are
in-memory object offsets (`+N`). Serializer struct: `+12 base, +16 cur, +20 end`; inline reads do
`lwz/lbz/ld @ cur` then `cur += width` (refill `sub_829E2AE0` when short).

## Primitives (all unchanged vs disc, except address relocation)

| name | fn | wire format |
|---|---|---|
| u8/u32/u64 | inline (u8 via 8234BE40) | raw |
| idref | 821BAF68 / 8217EDD8 | one u32 object id |
| handle | 82A10470 | u32 id; only if id!=0 and `desc.flags & 0x4000` an inline `u32 classId + object` follows. Never occurs in this data (all plain u32) |
| link3 | 82A10388 | u8 tag; 0: ReadObject (u32 objId, u32 classId, Serialize); 1,2: u32 id; 3: null |
| linkA | 82A102B8 (via 82A0E278) | u8 tag; 0: u32 objId, u32 classId, virtual Serialize; 2: u32 id; 1,3: null |
| linkCB | 82A0E418 | u8 tag; 0: u32 objId, u32 classId, then struct callback; 2: u32 id; 1,3: null |
| wrapStruct | 822041A0 (ser, typeHash, callback, dst, desc) | u32 id, u32 typeHash (NOT a length), then callback(dst,ser) |
| wrapEmb | 822040A8 (ser, dst, desc) | u32 id, u32 typeHash, then `dst->vtbl[+8]` Serialize of an embedded object |
| bulk array | 829E2B70 | `count*size` raw bytes (u32 elements, byte-swap each) |
| array<T> | header `{data, packed}`, count = packed>>18 | `u32 n` then n elements of the element primitive |
| string | 829F11A8 | u32 len; if len: len+1 bytes (wide variant: (len+1)*2) |

Scope/profile bookkeeping (82A105D8, 82A0ED88) reads no bytes. Link tag histogram in real data: link3 {0:5, 3:450},
linkA {0:28, 3:2}, linkCB {0:888}; tags 1/2 never observed (behaviour above is from code).

## Per-class spec

Vtable: slot0 dtor, slot1 = 829D83E8, slot2 = Serialize. Sizes/create fns from `classes_tu.json`.

### DLCAddon (size 8, no create fn, abstract). Serialize 8258A758 = `blr`. Reads nothing.
### DLCManagedObjectAddon (size 36, abstract). Serialize 821B0308 (new)
DLCAddon::Serialize; `u32 n`; n raw u32 -> array@+8 (ids). (+16 is a runtime ManagedObject* cache.)

### DLCCreditsAddon (16, create 821F71B8, Serialize 821EB120, vt 8200FA88)
parent (empty); `u32 n; n x handle` -> array@+8 (Credit).

### DLCMissionAddon (16, create 821CEA78, Serialize 82180FA8, vt 8200E278)
parent (empty); handle -> +12 (MissionItem). (+8 is runtime.)

### DLCLoadOnDemandAddon (16, create 821F7278, Serialize 821E2650, vt 8200F4D0)
parent; `u32 n; n x idref` -> array@+8 (ManagedObject ids).

### DLCGraphAddon (24, create 821E2598, Serialize 821BF468, vt 8200EB78)
parent; handle -> +8 (GraphRuleBook); idref -> +12 (Graph); `u32 n; n x link3` -> array@+16 (IGraphVariable;
inline objects are GraphVariable: parent empty, `u32 -> +8, u32 -> +12`).

### DLCLocalizationAddon (20, create 821E27E0, Serialize 821B00E8, vt 8200EBC0)
parent; `u32 n; n x linkCB` -> array@+8; callback 82421BB8 (SuppPackagesHandle, 8 B): `u32 -> +0, idref -> +4`.

### DLCExtraOasisInfoAddon (16, create 826BE548, Serialize 826AC2F8, vt 82051128)
parent; `u32 n; n x linkCB` -> array@+8; callback 826E04D8 (ExtraOasisInfo, 16 B, disc code unchanged):
`u32 +0, u32 +4, u32 +8, u8 +0xC`.

### DLCGamePlayAddon (140, create 826B7190, Serialize 826C54E0, vt 820503F8)
parent; `u32 -> +8`; wrapStruct (hash 0x5AF7C612, callback 827EAE58 TutorialMenuInfo) at +0x1C:
`string -> +4, string -> +8, u32 +0xC, u32 +0x10, u8 +0x20, u32 +0x14, u32 +0x18, u8 +0x21, u8 +0x22`.

### DLCGameplaySettingsAddon (248, create 826BE608, Serialize 826C5578, vt 82051170)
parent; 5 x wrapStruct (callback 8263E938 GlobalDifficultySettings, 9 x u32 at +0..+0x20) at +0x38+36k;
`u32 +0x10; u32 +0x14; u64 +0x08; u32 +0x18; u32 +0x1C;` array@+0x20 as `u32 n + n raw u32`;
`u32 +0x28; u32 +0x2C; u32 +0x30;` `u32 n; n x wrapStruct(hash 0x763FF24D, cb 822D0D60: u32 +0, u32 +4)` -> array@+0xEC (8 B elems);
`u32 +0x34; u8 +0xF4`.

### DLCBehaviorAddon (80, create 826C4C10, Serialize 826C50D8, vt 820519F0; ctor chain via 826C3A58, dtor 826C3B10)
parent = DLCManagedObjectAddon (`u32 n + n raw u32` @+8); handle -> +36 (BaseDuelPack); linkA -> +40 (owned
GoDuelDataAddon); `u32 n; n x handle` -> array@+44 (ActionBlock); `u32 n; n x handle` -> array@+52; handle -> +60;
`u32 n; n x wrapStruct(hash 0x9DE9A987, cb 82211840 AnimPair: handle@0, handle@4)` -> array@+64 (8 B elems).

### DLCWorldComponent (24, create 821FAF10, Serialize 821EB7B8, vt 8200FAD0)
WorldComponent::Serialize (8249BBB0: DLCAddon-style empty parent, idref -> +8); `u32 n(=18); n x handle` -> array@+12 (DLCAddon).

### WorldMetaData (20, create 824B0900, Serialize 8249C738, vt 82035608)
WorldComponent::Serialize (idref -> +8); `u32 n; n x linkA` -> array@+12 (owned WorldMetaAttribute: size 4, Serialize 8258A758, empty; create 82492E80).

### DuelPackAddon (2800, create 827305D8, Serialize 82757170, vt 82057604, dtor 82726E88)
1. `DuelPack::Serialize` 82754CC0 (identical to disc 82727420 except 10 thread-id constants in allocator selection).
   DuelPack size 1836 on both builds. DuelPack/BaseDuelPack/ManagedObject Serialize chain is unchanged and ends in an empty parent.
2. **Beyond DuelPack** (exact):
   - 5 x wrapStruct(AIDataDifficultySettingsAddon, cb 826CFC60: one u32 (float)) -> dst obj+2780+4k.
   - wrapEmb at obj+1836: **ChargeAction** (788 B, create 8272FD20, Serialize 82756BE0):
     19 x wrapEmb DuelAction at +4+36k; two arrays @+688 and @+712: `u32 n + n raw u32`;
     7 x u32 -> +736..+760 (step 4); `u32 n; n x linkCB` -> array@+764 (AttackByEnemy 12 B, create 8270F328, cb 8270F2A0: `u32 -> +0; idref -> +8`).
   - wrapEmb at obj+2624: **ShapeShift** (116 B, create 8271FA78, Serialize 82757518): 3 x wrapEmb DuelAction at +4,+40,+76; `u32 -> +112`.
   - `u32 n; n x linkA` -> array@+2740; `u32 n; n x linkA` -> array@+2760. Elements are StruggleActionAddon (44 B, create 8271FB38,
     Serialize 827575A0): `u32 -> +4; wrapEmb DuelAction @+8`.
   - DuelAction (36 B, Serialize 82754AA0, disc class, unchanged): `u32 +4; u32 +8; wrapEmb ActionOffSet @+12 (cb: 3 x link3 of OffSet); u32 n; n x linkA` -> array@+28 (AlternateDuelAction: `u32 +4; u32 +8; wrapEmb ActionOffSet @+12`, Serialize 827549F0).
     OffSet (48 B, 826DAA68): `u32 +32, u32 +36, 16 bytes (vec4) +16, linkA +40 (RangeRatio: u32 +4, u32 +8)`.
   - Other new classes reached: GoDuelDataAddon (264 B, create 8272F4A0, Serialize 82752BF0: 5 x wrapStruct GoalDifficultySettingsAddon at +4+52k);
     GoalDifficultySettingsAddon (52 B, create 82724ED8, cb 82700430: `u32 +0, u32 +4, u8 +0x30, u32 +8..+0x24 (8 x u32), u32 n; n x linkA -> array@+0x28` of WeakStateData: `u32 +4,+8,+12,+16, u8 +20,+21,+22`, disc class unchanged).
   - Boundary offsets of the DuelPack part end in body bytes: 44949/5297/36107/21704/38041/31955; tails 1366/842/859/859/1035/859 B.

## Critical questions

**(a) Did the TU change a parent's Serialize?** No byte-affecting change.
- ManagedObject/BaseDuelPack Serialize 824D11F0 = `b 8258A758` (empty); disc twin 82328258 -> `b 827AE388` = `blr`. Same behaviour.
- WorldComponent::Serialize 8249BBB0 (disc 8247D130): 0 non-address diffs; empty parent + idref.
- DuelPack::Serialize 82754CC0 (disc 82727420): only 10 `cmpwi` thread-id constants differ (allocator choice, no stream effect).
- Class sizes of ManagedObject, WorldComponent, BaseDuelPack, DuelPack identical on disc and TU.
- 829D83E8 (disc 8299CEF0, 128 B): shared vtable slot+4, `fn(obj, loader)`: stores obj in loader+28, logs error via 82A0B580 if the
  loader state byte is clear, tail-calls 82A18518 (post-load fixup / scope end). Reads no stream bytes; "changed" = relocated callee/global addresses only.
- Static closure of the 12 new Serialize roots (256 functions): only non-address diff is CRT fn 82AC4A60. Dynamic closure (253 functions on real data): all disc twins identical modulo addresses.
  So the disc-era PC parent code reads the same bytes; PC DLL only needs the new classes.

**(b) DuelPackAddon beyond DuelPack:** the list in "DuelPackAddon" step 2 above.

## Caveats
- Nested disc classes inside DuelPack (unchanged code) were verified only dynamically on the 6 DuelPackAddon objects; DuelPackAddon's `find_duel_pack_end` in dlcspec searches the tail start (unique hit per object, agrees with emulator boundary).
- Inline-handle (flag 0x4000) and link tags 1/2 never seen; semantics from code.
- The PC DLL must register descriptors for the new classes (ChargeAction, ShapeShift, AIDataDifficultySettingsAddon, GoalDifficultySettingsAddon, GoDuelDataAddon, StruggleActionAddon, AttackByEnemy, WorldMetaAttribute, DLC*Addon) with matching ids/parents, and the object layouts above (offsets) must be used for member storage.
- Bulk arrays and nested u32 arrays are raw big-endian on 360.
