"""Reference parser for the 360 Epilogue-DLC classes that the PC exe lacks.

Each function below is a hand transcription of the title-update (TU) Serialize function named
in its docstring (see notes/dlc_class_serialize.md for the same spec in prose).  The parser reads a
360 object body (big-endian, as stored in the forge, *including* the leading u32 objId / u32 classId)
and must consume exactly len(body) bytes.

Usage:
    python tools/research/dlcspec.py            # parse every DLC object of the 14 classes, report bytes vs body length
    python tools/research/dlcspec.py --emu      # additionally run the TU's own PPC code (tools/research/dlcemu.py) on each object
                                       # and compare the consumed length (and the DuelPack/addon boundary)

Primitive semantics (all big-endian, read straight from the stream):
  u8/u32          raw
  idref           u32 object id               (sub_8217EDD8 / sub_821BAF68)
  handle          u32 object id; if id != 0 and desc.flags & 0x4000: u32 classId + nested body (never seen here)
                                              (sub_82A10470)
  link3  (A10388) u8 tag; 0: ReadObject  (u32 objId, u32 classId, body)  1|2: u32 id   3: null
  linkA  (A102B8) u8 tag; 0: u32 objId, u32 classId, body                 2: u32 id     1|3: null
  linkCB (A0E418) u8 tag; 0: u32 objId, u32 classId, callback body        2: u32 id     1|3: null
  wrap            u32 id, u32 classId(type hash, not checked), struct body   (sub_822041A0 / sub_822040A8)
  bulk            count*size raw bytes                                        (sub_829E2B70)
  string          u32 len; if len: len+1 bytes (NUL included)                 (sub_829F11A8)
"""
from __future__ import annotations

import json
import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
sys.path[:0] = [HERE, os.path.dirname(HERE)]  # tools/research/, tools/
import datafile  # noqa: E402
import forge  # noqa: E402

DLC_FORGE = os.path.join(ROOT, "assets", "epilogue", "Data360_DLCWorld.forge")
CLASSES = os.path.join(ROOT, "out", "x360", "classes_tu.json")


class Overrun(Exception):
    pass


class Bad(Exception):
    pass


class R:
    def __init__(self, b, pos=0):
        self.b, self.p = b, pos
        self.stats = {}

    def need(self, n):
        if self.p + n > len(self.b):
            raise Overrun(self.p)

    def u8(self):
        self.need(1)
        v = self.b[self.p]
        self.p += 1
        return v

    def u32(self):
        self.need(4)
        v = struct.unpack_from(">I", self.b, self.p)[0]
        self.p += 4
        return v

    def raw(self, n):
        self.need(n)
        self.p += n

    def count(self, limit=100000):
        n = self.u32()
        if n > limit:
            raise Bad("count %d" % n)
        return n


# ---------------------------------------------------------------- primitives
def handle(r):
    return r.u32()


def idref(r):
    return r.u32()


def string(r):
    n = r.count(1 << 16)
    if n:
        r.raw(n + 1)


def tagstat(r, kind, tag):
    r.stats[(kind, tag)] = r.stats.get((kind, tag), 0) + 1


def link3(r):
    tag = r.u8()
    tagstat(r, "link3", tag)
    if tag == 0:
        read_object(r)
    elif tag in (1, 2):
        r.u32()
    elif tag != 3:
        raise Bad("link3 tag %d" % tag)


def linkA(r):
    tag = r.u8()
    tagstat(r, "linkA", tag)
    if tag == 0:
        read_object(r)
    elif tag == 2:
        r.u32()
    elif tag not in (1, 3):
        raise Bad("linkA tag %d" % tag)


def linkCB(r, cb):
    tag = r.u8()
    tagstat(r, "linkCB", tag)
    if tag == 0:
        r.u32()
        r.u32()
        cb(r)
    elif tag == 2:
        r.u32()
    elif tag not in (1, 3):
        raise Bad("linkCB tag %d" % tag)


def wrap(r, cb):
    r.u32()  # object id (registered in the id map)
    r.u32()  # class / type hash
    cb(r)


def array(r, elem, limit=100000):
    for _ in range(r.count(limit)):
        elem(r)


# ---------------------------------------------------------------- nested structs / objects
def empty(r):
    pass


def graph_variable(r):                 # GraphVariable (disc class) sub_823EA698; parent empty
    r.u32()                            # +8
    r.u32()                            # +12


def world_meta_attribute(r):           # WorldMetaAttribute sub_8258A758 (empty)
    pass


def aidata_difficulty_addon(r):        # AIDataDifficultySettingsAddon sub_826CFC60, size 4
    r.u32()                            # +0 (float multiplier)


def global_difficulty_settings(r):     # GlobalDifficultySettings sub_8263E938, size 36
    for _ in range(9):
        r.u32()                        # +0 .. +0x20


def state_movement_range(r):           # StateMovementRange sub_822D0D60, size 8
    r.u32()
    r.u32()


def anim_pair(r):                      # AnimPair sub_82211840, size 8
    handle(r)
    handle(r)


def tutorial_menu_info(r):             # TutorialMenuInfo sub_827EAE58, size 36
    string(r)                          # +4
    string(r)                          # +8
    r.u32()                            # +0xC
    r.u32()                            # +0x10
    r.u8()                             # +0x20
    r.u32()                            # +0x14
    r.u32()                            # +0x18
    r.u8()                             # +0x21
    r.u8()                             # +0x22


def supp_packages_handle(r):           # SuppPackagesHandle sub_82421BB8, size 8
    r.u32()                            # +0
    idref(r)                           # +4


def extra_oasis_info(r):               # ExtraOasisInfo sub_826E04D8, size 16
    r.u32()                            # +0
    r.u32()                            # +4
    r.u32()                            # +8
    r.u8()                             # +0xC


def attack_by_enemy(r):                # AttackByEnemy sub_8270F2A0, size 12 (new)
    r.u32()                            # +0 EntityDescriptorNPCSubType
    idref(r)                           # +8 DuelAttackData (id)


def range_ratio(r):                    # RangeRatio sub_8221A360
    r.u32()                            # +4
    r.u32()                            # +8


def off_set(r):                        # OffSet sub_826DAA68, size 48
    r.u32()                            # +32 OffSetType
    r.u32()                            # +36 OffSetRefType
    r.raw(16)                          # +16 (4 x f32, VMX load)
    linkA(r)                           # +40 RangeRatio (owned link)


def action_off_set(r):                 # ActionOffSet (3 owned OffSet links)
    for _ in range(3):
        link3(r)


def alternate_duel_action(r):          # AlternateDuelAction sub_827549F0, size 28
    r.u32()                            # +4
    r.u32()                            # +8 (id)
    wrap(r, action_off_set)            # +12 ActionOffSet (embedded)


def duel_action(r):                    # DuelAction sub_82754AA0, size 36
    r.u32()                            # +4
    r.u32()                            # +8 (id)
    wrap(r, action_off_set)            # +12 ActionOffSet (embedded)
    array(r, linkA)                    # +28 array<owned AlternateDuelAction>


def charge_action(r):                  # ChargeAction sub_82756BE0, size 788 (new)
    for _ in range(19):                # +4 .. +652, stride 36
        wrap(r, duel_action)
    for _ in range(2):                 # +688, +712: u32 array via bulk read
        n = r.count()
        r.raw(4 * n)
    for _ in range(7):                 # +736 .. +760
        r.u32()
    array(r, lambda r: linkCB(r, attack_by_enemy))   # +764 array<AttackByEnemy>


def shape_shift(r):                    # ShapeShift sub_82757518, size 116 (new)
    for _ in range(3):                 # +4, +40, +76
        wrap(r, duel_action)
    r.u32()                            # +112


def struggle_action_addon(r):          # StruggleActionAddon sub_827575A0, size 44 (new)
    r.u32()                            # +4 IngredientProjectionType
    wrap(r, duel_action)               # +8 DuelAction (embedded)


def goal_difficulty_settings_addon(r):  # GoalDifficultySettingsAddon sub_82700430, size 52 (new)
    r.u32()                            # +0
    r.u32()                            # +4
    r.u8()                             # +0x30
    for _ in range(8):                 # +8 .. +0x24
        r.u32()
    array(r, linkA)                    # +0x28 array<owned link>


def go_duel_data_addon(r):             # GoDuelDataAddon sub_82752BF0, size 264 (new)
    for _ in range(5):                 # +4 + 52*k
        wrap(r, goal_difficulty_settings_addon)


def weak_state_data(r):                # WeakStateData (disc class) sub_826D9080, size 24
    r.u32()                            # +4 WeakStateType
    r.u32()                            # +8
    r.u32()                            # +12
    r.u32()                            # +16
    r.u8()                             # +20
    r.u8()                             # +21
    r.u8()                             # +22


OBJECTS = {                            # classes that may appear as inline (tag 0) objects here
    "GraphVariable": graph_variable,
    "WorldMetaAttribute": world_meta_attribute,
    "GoDuelDataAddon": go_duel_data_addon,
    "StruggleActionAddon": struggle_action_addon,
    "AlternateDuelAction": alternate_duel_action,
    "OffSet": off_set,
    "RangeRatio": range_ratio,
    "WeakStateData": weak_state_data,
}
_cls = None


def class_ids():
    global _cls
    if _cls is None:
        d = json.load(open(CLASSES))
        _cls = {int(v["id"], 16): k for k, v in d.items()}
    return _cls


def read_object(r):
    """ReadObject: u32 objId, u32 classId, then the class Serialize."""
    r.u32()
    cid = r.u32()
    name = class_ids().get(cid)
    fn = OBJECTS.get(name)
    if fn is None:
        raise Bad("inline object of class %s (%#x)" % (name, cid))
    fn(r)


# ---------------------------------------------------------------- the 14 classes (body starts after objId/classId)
def dlc_addon(r):                      # DLCAddon sub_8258A758 (empty); ManagedObject has no payload either
    pass


def dlc_managed_object_addon(r):       # DLCManagedObjectAddon sub_821B0308 (new)
    dlc_addon(r)
    n = r.count()                      # +8 array<u32> (raw ids)
    r.raw(4 * n)


def dlc_credits_addon(r):              # sub_821EB120
    dlc_addon(r)
    array(r, handle)                   # +8 array<handle<Credit>>


def dlc_mission_addon(r):              # sub_82180FA8
    dlc_addon(r)
    handle(r)                          # +12 MissionItem


def dlc_load_on_demand_addon(r):       # sub_821E2650
    dlc_addon(r)
    array(r, idref)                    # +8 array<ManagedObject id>


def dlc_graph_addon(r):                # sub_821BF468
    dlc_addon(r)
    handle(r)                          # +8 GraphRuleBook
    idref(r)                           # +12 Graph
    array(r, link3)                    # +16 array<owned GraphVariable>


def dlc_localization_addon(r):         # sub_821B00E8
    dlc_addon(r)
    array(r, lambda r: linkCB(r, supp_packages_handle))   # +8 array<SuppPackagesHandle>


def dlc_extra_oasis_info_addon(r):     # sub_826AC2F8
    dlc_addon(r)
    array(r, lambda r: linkCB(r, extra_oasis_info))       # +8 array<ExtraOasisInfo>


def dlc_gameplay_addon(r):             # sub_826C54E0
    dlc_addon(r)
    r.u32()                            # +8
    wrap(r, tutorial_menu_info)        # +0x1C TutorialMenuInfo


def dlc_gameplay_settings_addon(r):    # sub_826C5578
    dlc_addon(r)
    for _ in range(5):                 # +0x38 + 36*k
        wrap(r, global_difficulty_settings)
    r.u32()                            # +0x10
    r.u32()                            # +0x14
    r.raw(8)                           # +0x08 (u64)
    r.u32()                            # +0x18
    r.u32()                            # +0x1C
    n = r.count()                      # +0x20 array<u32> (raw)
    r.raw(4 * n)
    r.u32()                            # +0x28
    r.u32()                            # +0x2C
    r.u32()                            # +0x30
    array(r, lambda r: wrap(r, state_movement_range))     # +0xEC array<StateMovementRange> (8-byte elements)
    r.u32()                            # +0x34
    r.u8()                             # +0xF4


def dlc_behavior_addon(r):             # sub_826C50D8
    dlc_managed_object_addon(r)
    handle(r)                          # +36 BaseDuelPack
    linkA(r)                           # +40 owned GoDuelDataAddon
    array(r, handle)                   # +44 array<ActionBlock>
    array(r, handle)                   # +52 array<ActionBlock>
    handle(r)                          # +60 AnimSet
    array(r, lambda r: wrap(r, anim_pair))                # +64 array<AnimPair>


def world_component(r):                # WorldComponent sub_8249BBB0
    dlc_addon(r)
    idref(r)                           # +8


def dlc_world_component(r):            # sub_821EB7B8
    world_component(r)
    array(r, handle)                   # +12 array<DLCAddon>


def world_meta_data(r):                # sub_8249C738
    world_component(r)
    array(r, linkA)                    # +12 array<owned WorldMetaAttribute>


def duel_pack_addon_tail(r):           # DuelPackAddon::Serialize after DuelPack::Serialize (sub_82754CC0)
    for _ in range(5):                 # +2780 .. +2796
        wrap(r, aidata_difficulty_addon)
    wrap(r, charge_action)             # +1836 ChargeAction (embedded)
    wrap(r, shape_shift)               # +2624 ShapeShift (embedded)
    array(r, linkA)                    # +2740 array<owned StruggleActionAddon>
    array(r, linkA)                    # +2760 array<owned StruggleActionAddon>


def find_duel_pack_end(b):
    """The DuelPack part (unchanged disc code) is not re-implemented here; locate where the addon part starts by
    searching for the unique offset from which duel_pack_addon_tail consumes exactly to the end."""
    hits = []
    for p in range(len(b) - 2500, len(b) - 100):
        if p < 8:
            continue
        r = R(b, p)
        try:
            duel_pack_addon_tail(r)
        except (Overrun, Bad):
            continue
        if r.p == len(b):
            hits.append(p)
    return hits


CLASS_FNS = {
    "DLCCreditsAddon": dlc_credits_addon,
    "DLCMissionAddon": dlc_mission_addon,
    "DLCLoadOnDemandAddon": dlc_load_on_demand_addon,
    "DLCGraphAddon": dlc_graph_addon,
    "DLCLocalizationAddon": dlc_localization_addon,
    "DLCExtraOasisInfoAddon": dlc_extra_oasis_info_addon,
    "DLCGamePlayAddon": dlc_gameplay_addon,
    "DLCGameplaySettingsAddon": dlc_gameplay_settings_addon,
    "DLCBehaviorAddon": dlc_behavior_addon,
    "DLCWorldComponent": dlc_world_component,
    "WorldMetaData": world_meta_data,
}
TARGETS = list(CLASS_FNS) + ["DuelPackAddon"]


def load_dlc_objects():
    fg = forge.Forge.open(DLC_FORGE)
    df = datafile.DataFile.parse(fg.read(fg.find("DLCWorld")))
    ids = class_ids()
    out = []
    for oid, obj in df.objects:
        cid, size, nl = struct.unpack_from(">III", obj)
        name = ids.get(cid)
        if name in TARGETS:
            nm = obj[12:12 + nl].split(b"\0")[0].decode("latin-1")
            out.append((name, oid, nm, obj[len(obj) - size:]))
    return out


def parse(name, body):
    """-> (bytes consumed, extra info)."""
    r = R(body, 8)                     # objId, classId already consumed by ReadObject
    if struct.unpack_from(">I", body, 0)[0] == 0:
        raise Bad("objId 0")
    if name == "DuelPackAddon":
        hits = find_duel_pack_end(body)
        if len(hits) != 1:
            raise Bad("tail search found %d candidates %s" % (len(hits), hits[:5]))
        r2 = R(body, hits[0])
        duel_pack_addon_tail(r2)
        return r2.p, {"duelpack_end": hits[0], "tail": r2.p - hits[0], "stats": r2.stats}
    CLASS_FNS[name](r)
    return r.p, {"stats": r.stats}


def main(argv):
    emu = "--emu" in argv
    verbose = "-v" in argv
    emu_res = {}
    if emu:
        import dlcemu
        emu_res = dlcemu.run_all(load_dlc_objects())
    ok = bad = 0
    per = {}
    tags = {}
    for name, oid, nm, body in load_dlc_objects():
        try:
            used, info = parse(name, body)
            status = "OK" if used == len(body) else "MISMATCH"
        except (Overrun, Bad) as ex:
            used, info, status = -1, {"err": repr(ex)}, "ERR"
        line = "%-26s %-12d %-26s body %6d consumed %6d  %s" % (name, oid, nm[:26], len(body), used, status)
        if emu:
            e = emu_res.get(oid)
            if e is None:
                line += "  emu: n/a"
            else:
                line += "  emu: consumed %s%s" % (e["consumed"], " boundary %s" % e["boundary"] if e.get("boundary") else "")
                if e["consumed"] != len(body):
                    status = "EMU-MISMATCH"
                if e.get("boundary") is not None and info.get("duelpack_end") != e["boundary"]:
                    status = "BOUNDARY-MISMATCH"
        if verbose or status != "OK":
            if info.get("err"):
                line += "  " + info["err"]
        print(line)
        for k, v in info.get("stats", {}).items():
            tags[k] = tags.get(k, 0) + v
        if status == "OK":
            ok += 1
        else:
            bad += 1
        per.setdefault(name, [0, 0])[0 if status == "OK" else 1] += 1
    print()
    for k, (a, b) in per.items():
        print("%-26s ok %d  bad %d" % (k, a, b))
    print("link tag histogram:", dict(sorted(tags.items(), key=lambda kv: str(kv[0]))))
    print("TOTAL ok %d  bad %d" % (ok, bad))
    return 0 if bad == 0 else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
