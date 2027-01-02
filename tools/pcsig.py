"""Byte-signature generator for the PC engine (Steam dump + GOG exe).

For every symbol in SYMS (Steam VA) it builds the shortest masked byte pattern that matches exactly once in
.text of BOTH images, then writes out/build/sigs.json and src/core/sigs_generated.h.

Kinds (runtime resolution, `m` = address of the pattern match):
  0 FUNC      address = m + operand_off          (operand_off is 0 unless the pattern starts inside the function,
                                                  then it is negative)
  1 GLOBAL    address = *(u32*)(m + operand_off) (the dword is the VA of the global: disp32 / imm32 operand)
  2 CALLSITE  address = m + operand_off          (operand_off = offset of the call/jmp opcode in the match)
  3 CALLTARGET address = target of the E8 call at m + operand_off (rel32 resolved); for tiny functions

Masking: rel32 of call/jmp/jcc, any imm32/disp32 that looks like a VA (0x400000..0x1110000).
Looser levels (fallback only): level 1 also masks every disp32/imm32 > 0xFF, level 2 also masks disp8 > 0x7F.

Usage: python tools/pcsig.py                     all symbols, writes both files (about 100 s)
       python tools/pcsig.py --update NAME ...   only these symbols, merged into both files
       python tools/pcsig.py NAME ...            only these symbols, prints them and writes nothing
       python tools/pcsig.py --verify-only       all symbols, prints them and writes nothing
"""
import argparse, json, os, re, struct, sys
import capstone, pefile
import games

if __name__ == "__main__":  # before the exes are read
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", metavar="NAME", help="symbols to look up (default: all)")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--update", action="store_true", help="merge the named symbols into the two files")
    mode.add_argument("--verify-only", action="store_true", help="write nothing")
    opts = ap.parse_args()
    if opts.update and not opts.names: ap.error("--update needs the names of the symbols")

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE = 0x400000
STEAM_DUMP = os.path.join(ROOT, "out", "pcexe", "pop_dump.exe")
GOG_EXE = os.path.join(games.GOG, "Prince of Persia.exe")
TEXT_LO, TEXT_HI = 0x401000, 0x401000 + 0x923f1c
VA_LO, VA_HI = 0x400000, 0x1110000

MD = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
MD.detail = True


class Image:
    def __init__(self, name, data):
        self.name, self.data = name, data
        self.text = data[TEXT_LO - BASE: TEXT_HI - BASE]
        self.cache = {}

    def rd(self, va, n):
        return self.data[va - BASE: va - BASE + n]

    def u32(self, va):
        return struct.unpack_from("<I", self.data, va - BASE)[0]

    def count(self, pat, cap=2):
        """pat: list of int|None. -> list of up to `cap` match VAs"""
        key = (tuple(pat), cap)
        if key in self.cache:
            return self.cache[key]
        rx = re.compile(b"".join(re.escape(bytes([b])) if b is not None else b"." for b in pat), re.S)
        out = []
        pos = 0
        while len(out) < cap:
            m = rx.search(self.text, pos)
            if not m:
                break
            out.append(m.start() + TEXT_LO)
            pos = m.start() + 1
        self.cache[key] = out
        return out

    def callers(self, f):
        rx = re.compile(b"[\xe8\xe9]", re.S)
        out = []
        t = self.text
        for m in rx.finditer(t):
            i = m.start()
            if i + 5 > len(t):
                continue
            src = TEXT_LO + i
            if (src + 5 + struct.unpack_from("<i", t, i + 1)[0]) & 0xffffffff == f:
                out.append(src)
        return out

    def imm_refs(self, va):
        pat = re.escape(struct.pack("<I", va))
        return [m.start() + TEXT_LO for m in re.finditer(pat, self.text, re.S)]


def load_gog():
    pe = pefile.PE(GOG_EXE)
    img = bytearray(pe.OPTIONAL_HEADER.SizeOfImage)
    for s in pe.sections:
        d = s.get_data()
        img[s.VirtualAddress: s.VirtualAddress + len(d)] = d
    return Image("gog", bytes(img)), pe


STEAM = Image("steam", open(STEAM_DUMP, "rb").read())
GOG, GOG_PE = load_gog()


# --- masking -----------------------------------------------------------------------------------------------
def vaish(v):
    return VA_LO <= v < VA_HI


def ins_pattern(img, ins, level):
    """-> list of int|None for the bytes of the instruction"""
    b = list(ins.bytes)
    wild = [False] * len(b)
    code = ins.bytes
    rel = ins.mnemonic in ("call", "jmp") or ins.mnemonic.startswith("j") or ins.mnemonic in ("loop",)
    if ins.imm_size == 4:
        v = struct.unpack_from("<I", code, ins.imm_offset)[0]
        if rel or vaish(v) or (level >= 1 and v > 0xFF):
            for k in range(4):
                wild[ins.imm_offset + k] = True
    if ins.disp_size == 4:
        v = struct.unpack_from("<I", code, ins.disp_offset)[0]
        if vaish(v) or (level >= 1 and v > 0xFF and v < 0xFFFFFF00):
            for k in range(4):
                wild[ins.disp_offset + k] = True
    if level >= 2 and ins.disp_size == 1 and code[ins.disp_offset] > 0x7F:
        wild[ins.disp_offset] = True
    return [None if w else x for x, w in zip(b, wild)]


def operand_dword(ins):
    """offset of the 4-byte VA-like operand within the instruction (disp preferred), else None"""
    code = ins.bytes
    if ins.disp_size == 4 and vaish(struct.unpack_from("<I", code, ins.disp_offset)[0]):
        return ins.disp_offset
    if ins.imm_size == 4 and vaish(struct.unpack_from("<I", code, ins.imm_offset)[0]):
        return ins.imm_offset
    return None


def disasm(img, va, n=48, until_ret=True):
    out = []
    for ins in MD.disasm(img.rd(va, n * 15), va):
        out.append(ins)
        if len(out) >= n:
            break
        if until_ret and ins.mnemonic in ("ret", "retn") and img.rd(ins.address + ins.size, 1) in (b"\xcc", b"\x90"):
            break
    return out


def func_start(img, va, maxback=0x3000):
    o = va - BASE
    d = img.data
    for k in range(o, o - maxback, -1):
        if d[k - 1] == 0xCC and d[k] != 0xCC:
            return k + BASE
    return va


# --- window search -----------------------------------------------------------------------------------------
MIN_CONCRETE = 8
MAX_LEN = 72


def search_windows(ins_list, ti, need_ins, levels=(0, 1, 2), starts=None, want_dword=False):
    """ins_list: instructions (steam), ti: index of target instruction.
    Yield best (pattern, start_idx, level) such that pattern covers ins[ti] and matches once in both images."""
    best = None
    for level in levels:
        pats = [ins_pattern(STEAM, i, level) for i in ins_list]
        for si in starts if starts is not None else range(0, ti + 1):
            pat = []
            last = ti if need_ins else si
            for k in range(si, len(ins_list)):
                pat += pats[k]
                if k < ti or len(pat) > MAX_LEN:
                    if len(pat) > MAX_LEN:
                        break
                    continue
                if sum(1 for x in pat if x is not None) < MIN_CONCRETE:
                    continue
                s = STEAM.count(pat)
                if len(s) == 0 or ins_list[si].address not in s:
                    break
                g = GOG.count(pat)
                if len(g) == 0:
                    break  # longer patterns cannot match either
                if len(s) == 1 and len(g) == 1:
                    cand = (len(pat), level, si, list(pat), g[0])
                    if best is None or cand[:3] < best[:3]:
                        best = cand
                    break
            if best is not None and best[1] == level and si == (starts[0] if starts else 0):
                return best
        if best is not None:
            return best
    return best


# --- symbol table ---------------------------------------------------------------------------------------
FUNCS = {
    "PendulumBone_Update": 0xA819F0, "SkinnedSoftBody_Step": 0x8FE260,
    "ClassManager_RegisterClass": 0x50A2B0, "ClassManager_Validate": 0x50F0B0, "RegisterClasses": 0x855400,
    "ReadObject": 0x515B50, "ReadObjectVariant": 0x5176E0, "ReadLink": 0x517640, "CreateObject": 0x509C50,
    "Ser_ReadU32Array": 0x40C070, "Ser_Refill": 0x4F08F0, "RegisterLoadedObject": 0x5137B0,
    "ForgeEntryLoader": 0x519EA0, "ForgeEntryHeaderRead": 0x5017B0, "OpenForge": 0x518FF0,
    "MountForge": 0x523E20, "ForgeAutoMount": 0x88C6D0, "LoadWorlds": 0x407150, "AppInit": 0x402380,
    "DuelBehavior_StanceEnter": 0x7CEDF0, "DuelPack_FindDefence": 0x7DF1B0, "DuelGoal_MayChangeMode": 0x7EF4D0, "DuelMgr_CreateInteraction": 0x7D5980, "DuelMgr_StartInteraction": 0x7DE130, "DuelMgr_SendEvent": 0x7E8290, "Action_IsDone": 0xA576F0, "Action_Time": 0xA57A80, "Action_Ratio": 0xA57EC0,
    "ParseCmdline": 0x406CB0, "PlatformString": 0x5202A0, "Alloc": 0x4E9D70, "Alloc2": 0x522AC0, "Logo_Play": 0x93D490, "Movie_Stop": 0x4163F0,
}
CALLSITES = {"RegisterClasses_ValidateCall": (0x855477, "RegisterClasses"), "WorldRegionMount_Call": (0x894e1c, "WorldRegionMount"), "LoadWorlds_Call": (0x4026BE, "LoadWorlds"), "TimeMgr_UpdateCall": (0x84643E, "Engine_UpdateTime"), "LogoName_Call": (0x93D558, "Logo_Play"), "Logo_StopCall": (0x90EA83, None),
             "Camera_ToViewCall": (0x9F617B, "Camera_PlaceViews"), "Input_UpdateCall": (0x846229, "Engine_FrameInput"),
             "PostEffects_DepthOfFieldTest": (0xAFB518, "PostEffects_Count")}  # not a call: `cmp byte [ebx+0x4fc], 0` in the function that draws the effects
# not calls either: instructions in the middle of functions that have no name here (src/extras/framesteps.cpp)
CALLSITES.update({n: (va, None) for n, va in {
    "Step_Camera1": 0x5B4F0A, "Step_Camera2": 0x6326C2, "Step_Camera3": 0x5E55FB, "Step_Slide": 0x62386A, "Step_Camera5": 0x5E5462,
    "Step_Camera6": 0x5E846B, "Step_Camera7": 0x5E84C8, "Step_CameraMax": 0x620196, "Step_Turn1": 0x7441ED, "Step_Turn2": 0x7432AF,
    "Step_Turn3": 0x7A4F3B,
    "Step_Pendulum": 0xA81F2F, "Physics_StepCall": 0x93F789, "Physics_LeastStep": 0xA66F32,
}.items()})
GLOBALS = {
    "g_GameOptionsPtr": 0xF30D34, "g_FrameSeconds": 0xE44EAC, "g_ClockPtr": 0xF38694,
    "g_ClassManager": 0xE48380, "g_ObjectManagerPtr": 0xF0E864, "g_LoadedObjRegistry": 0xE483B0,
    "g_BigFileMgrPtr": 0xF3335C, "g_SettingsPtr": 0xF0E824, "g_WorldManagerPtr": 0xF0E868,
    "g_AutoMountExclusions": 0xE8EC74, "g_ObjHeap": 0xF37420, "g_MemTracker": 0xF95598, "g_ForgeFlag": 0xE46324, "g_MissionMgrPtr": 0xF0E86C,
    "g_MovieHostPtr": 0xF0E820,
    "g_LocMgr": 0xF38280, "g_NameMap": 0xF0E83C, "g_OasisMgr": 0xF3827C, "g_SoundMgrPtr": 0xF38288,
    "g_DuelMgrPtr": 0xF38130, "g_StateMgrPtr": 0xF37F28, "g_GameplaySettingsPtr": 0xF37F64, "g_DialogueMgrPtr": 0xF37F70, "g_TimeMgrPtr": 0xF38218, "g_PrincePtr": 0xF37F34, "TremorControl_Vtbl": 0xD68730, "g_ElikaPtr": 0xF37F38, "g_GameClock": 0xF33318, "g_CameraMgrPtr": 0xF38298, "g_SaveMgrPtr": 0xF0E85C, "g_OnDemandMgrPtr": 0xF0E82C, "g_ShaderMgrPtr": 0xF2F2E8,
    "g_InputMgrPtr": 0xF37F30, "g_InputDevicesPtr": 0xF0E804, "g_ButtonTables": 0xE8FB20, "g_MenuMgrPtr": 0xF0E808, "g_MenuPagesPtr": 0xF3819C, "g_PauseMgrPtr": 0xF0E860, "g_FrontEndObjectsPtr": 0xF0E868, "g_MagmaListType": 0xDDA658, "g_MagmaAreaType": 0xDDB9C8, "MagmaMgbFile_Vtbl": 0xD9CD38, "OutlineExtend_Vtbl": 0xDA1678,
}
# serializer helpers: filled in after reverse engineering (name -> steam VA)
HELPERS = {}
HELPER_FILE = os.path.join(ROOT, "tools", "pcsig_helpers.json")
if os.path.exists(HELPER_FILE):
    HELPERS = {k: int(v, 16) for k, v in json.load(open(HELPER_FILE)).items() if not k.startswith("_")}


def sig_for_func(va):
    ins = disasm(STEAM, va, 48)
    # windows starting at the function start first, then inside it (negative operand_off)
    r = search_windows(ins, 0, True, starts=[0])
    if r:
        return r[3], 0, 0, r
    for si in range(1, min(len(ins), 12)):
        r = search_windows(ins, si, True, starts=[si])
        if r:
            off = ins[0].address - ins[si].address
            return r[3], off, r[4] + off, r
    return None


def sig_for_instr(T, fva, max_cands=1, want_dword=False):
    """window around the single instruction at T (steam), with up to 6 instrs of lead-in."""
    ins = disasm(STEAM, fva, 400, until_ret=False)
    idx = next((i for i, x in enumerate(ins) if x.address == T), None)
    if idx is None:
        ins = disasm(STEAM, T, 40)
        idx = 0
    # candidate window starts: closest to the target first -> short patterns, then lead-in
    best = None
    for lead in range(0, min(idx, 8) + 1):
        si = idx - lead
        sub = ins[si:]
        r = search_windows(sub, lead, True, starts=[0])
        if r and (best is None or r[:2] < best[:2]):
            best = r + (sub,)
    # search_windows returns (len, level, si, pat, gogmatch)
    return best


def to_gog_va_func(match_gog, off):
    return match_gog + off


def build(only=None):
    res = {}
    fn_all = dict(FUNCS)
    fn_all.update(HELPERS)
    for name, va in fn_all.items():
        if only and name not in only:
            continue
        r = sig_for_func(va)
        if not r:
            bests = []
            for c in STEAM.callers(va):
                if STEAM.rd(c, 1) != b"\xe8":
                    continue
                b = sig_for_instr(c, func_start(STEAM, c))
                if b:
                    bests.append((b[0], b[1], c, b))
            if bests:
                bests.sort(key=lambda x: x[:3])
                _, _, c, b = bests[0]
                ln, level, si, pat, mg, sub = b
                pre = sum(i.size for i in sub[: si_of(sub, c)])
                gc = mg + pre
                rel = struct.unpack_from("<i", GOG.data, gc + 1 - BASE)[0]
                res[name] = {"kind": 3, "pattern": fmt(pat), "operand_off": pre, "steam_va": hex(va),
                             "gog_va": hex((gc + 5 + rel) & 0xffffffff), "level": level,
                             "steam_callsite": hex(c), "gog_callsite": hex(gc)}
                continue
            res[name] = {"error": "no unique signature in both images", "steam_va": hex(va)}
            continue
        pat, off, _, full = r
        mg = full[4]
        gva = mg + off  # off = target - window start (>=0 when window starts inside the function: negative)
        # sig_for_func: off = ins[0].address - ins[si].address <= 0, runtime: func = match + off
        res[name] = {"kind": 0, "pattern": fmt(pat), "operand_off": off, "steam_va": hex(va), "gog_va": hex(gva),
                     "level": full[1]}
    for name, (T, fname) in CALLSITES.items():
        if only and name not in only:
            continue
        fva = fn_all[fname] if fname else func_start(STEAM, T)
        best = sig_for_instr(T, fva)
        if not best:
            res[name] = {"error": "no unique signature", "steam_va": hex(T)}
            continue
        ln, level, si, pat, mg, sub = best
        # offset of the target instruction within pattern = bytes before it in the window
        pre = sum(i.size for i in sub[:si_of(sub, T)])
        res[name] = {"kind": 2, "pattern": fmt(pat), "operand_off": pre, "steam_va": hex(T),
                     "gog_va": hex(mg + pre), "level": level}
    for name, G in GLOBALS.items():
        if only and name not in only:
            continue
        res[name] = global_sig(name, G)
    return res


def si_of(sub, T):
    return next(i for i, x in enumerate(sub) if x.address == T)


def global_sig(name, G, max_cands=60):
    refs = STEAM.imm_refs(G)
    cands = []
    for p in refs:
        for back in range(1, 8):
            q = p - back
            for ins in MD.disasm(STEAM.rd(q, 15), q):
                if ins.address == q and ins.size >= back + 4:
                    off = operand_dword(ins)
                    if off is not None and q + off == p:
                        cands.append(ins)
                break
            else:
                continue
    # dedupe, prefer instrs that are typical loads (mov reg,[g]) and diverse functions
    seen, uniq = set(), []
    for c in cands:
        if c.address not in seen:
            seen.add(c.address)
            uniq.append(c)
    best = None
    tried = 0
    step = max(1, len(uniq) // max_cands)
    for c in uniq[::step][:max_cands]:
        fva = func_start(STEAM, c.address)
        r = sig_for_instr(c.address, fva)
        tried += 1
        if not r:
            continue
        ln, level, si, pat, mg, sub = r
        pre = sum(i.size for i in sub[: si_of(sub, c.address)])
        dw = operand_dword(c)
        key = (ln, level)
        if best is None or key < best[0]:
            best = (key, pat, pre + dw, mg, c, level)
        if ln <= 14 and level == 0:
            break
    if not best:
        return {"error": "no unique signature (%d refs, %d tried)" % (len(uniq), tried), "steam_va": hex(G)}
    _, pat, opoff, mg, c, level = best
    gv = GOG.u32(mg + opoff)
    return {"kind": 1, "pattern": fmt(pat), "operand_off": opoff, "steam_va": hex(G), "gog_va": hex(gv),
            "level": level, "steam_ref_instr": hex(c.address), "n_steam_refs": len(uniq)}


def fmt(pat):
    return " ".join("??" if b is None else "%02X" % b for b in pat)


# --- verification -------------------------------------------------------------------------------------------
def shape(img, va, n=40):
    out = []
    for i in disasm(img, va, n):
        ops = re.sub(r"0x[0-9a-f]+", "N", i.op_str)
        out.append(i.mnemonic + " " + ops)
    return out


def callees(img, va, n=300):
    r = []
    for i in disasm(img, va, n):
        if i.mnemonic == "call" and i.op_str.startswith("0x"):
            r.append(int(i.op_str, 16))
    return r


def verify(res):
    import difflib
    byname_s = {n: int(v["steam_va"], 16) for n, v in res.items() if "gog_va" in v and v["kind"] == 0}
    s2g = {int(v["steam_va"], 16): int(v["gog_va"], 16) for v in res.values() if "gog_va" in v and v["kind"] == 0}
    for n, v in res.items():
        if "gog_va" not in v:
            continue
        s, g = int(v["steam_va"], 16), int(v["gog_va"], 16)
        if v["kind"] == 0:
            a, b = shape(STEAM, s), shape(GOG, g)
            ratio = difflib.SequenceMatcher(None, a, b).ratio()
            cs, cg = callees(STEAM, s), callees(GOG, g)
            known = [(x, s2g[x]) for x in cs if x in s2g]
            ok = sum(1 for x, y in known if y in cg)
            ncs, ncg = len(STEAM.callers(s)), len(GOG.callers(g))
            v["verify"] = {"shape_ratio": round(ratio, 2), "known_callees_matched": "%d/%d" % (ok, len(known)),
                           "callees": "%d/%d" % (len(cs), len(cg)), "callers": "%d/%d" % (ncs, ncg)}
        elif v["kind"] == 3:
            a, b = shape(STEAM, s, 6), shape(GOG, g, 6)
            v["verify"] = {"shape_ratio": round(difflib.SequenceMatcher(None, a, b).ratio(), 2),
                           "callers": "%d/%d" % (len(STEAM.callers(s)), len(GOG.callers(g)))}
        elif v["kind"] == 2:
            a, b = shape(STEAM, s, 3), shape(GOG, g, 3)
            v["verify"] = {"shape_ratio": round(difflib.SequenceMatcher(None, a, b).ratio(), 2)}
            ins_g = disasm(GOG, g, 1)[0]
            tgt = int(ins_g.op_str, 16) if ins_g.op_str.startswith("0x") else None
            v["verify"]["gog_call_target"] = hex(tgt) if tgt else None
            v["verify"]["validate_gog"] = res.get("ClassManager_Validate", {}).get("gog_va")
        else:
            ns, ng = len(STEAM.imm_refs(s)), len(GOG.imm_refs(g))
            in_data = 0x9FF000 + BASE <= g < 0xBA8000 + BASE or True
            v["verify"] = {"text_refs": "%d/%d" % (ns, ng), "same_va": s == g}


def write_outputs(res):
    os.makedirs(os.path.join(ROOT, "out", "build"), exist_ok=True)
    json.dump(res, open(os.path.join(ROOT, "out", "build", "sigs.json"), "w"), indent=1)
    os.makedirs(os.path.join(ROOT, "src", "core"), exist_ok=True)
    L = ["// GENERATED by tools/pcsig.py - do not edit.", "#pragma once", "",
         "// kind 0 FUNC     : address = match + operand_off",
         "// kind 1 GLOBAL   : address = *(uint32_t*)(match + operand_off)  (dword operand holds the VA)",
         "// kind 2 CALLSITE : address = match + operand_off (offset of the call opcode)",
         "// kind 3 CALLTARGET: address = target of the E8 call at match + operand_off (c = m+off; c+5+*(int32*)(c+1))",
         "// Patterns match exactly once in .text of both the Steam (decrypted) and GOG builds.",
         "struct SigDef { const char* name; const char* pattern; int kind; int operand_off; };", "",
         "static const SigDef kSigs[] = {"]
    ok = {n: v for n, v in res.items() if "pattern" in v}
    for n, v in ok.items():
        L.append('    { "%s", "%s", %d, %d },' % (n, v["pattern"], v["kind"], v["operand_off"]))
    L.append("};")
    L.append("static const int kSigCount = sizeof kSigs / sizeof kSigs[0];")
    L += ["", "// name                              steam_va    gog_va"]
    for n, v in res.items():
        L.append("// %-34s %-11s %s" % (n, v.get("steam_va"), v.get("gog_va", "FAILED: " + v.get("error", ""))))
    open(os.path.join(ROOT, "src", "core", "sigs_generated.h"), "w").write("\n".join(L) + "\n")


if __name__ == "__main__":
    res = build(set(opts.names) or None)
    verify(res)
    if opts.update:  # merge into the last full result (a full run takes ~100 s)
        old = json.load(open(os.path.join(ROOT, "out", "build", "sigs.json")))
        old.update(res)
        import re  # sigs.json is a local file and may be older than the header in git
        have = re.findall(r'^    \{ "(\w+)"', open(os.path.join(ROOT, "src", "core", "sigs_generated.h")).read(), re.M)
        lost = sorted(set(have) - set(old))
        if lost:
            sys.exit("sigs.json does not know these symbols of sigs_generated.h, add them to the command: " + " ".join(lost))
        write_outputs(old)
    elif not opts.names and not opts.verify_only:
        write_outputs(res)
    for n, v in res.items():
        print(n, v.get("steam_va"), v.get("gog_va"), v.get("level"), v.get("error", ""), v.get("verify", ""))
