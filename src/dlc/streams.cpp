// Epilogue streamed sounds: mounts DataPC_StreamedSounds_dlc.forge and DataPC_StreamedSounds<Lang>_dlc.forge next
// to the game's stream forges, so stream lookups that miss in the base forges find the DLC entries.
//
// PC stream system (notes/pc_engine_map.md section 3, Steam VAs):
//  * Stream manager [0xF954F8], ctor 0xAC8AD0 (StreamMgrCtor). Three slots: +0x00 BigFile*[3], +0x0C file[3].
//    Slot 0 = DataPC_StreamedSounds.forge, slot 2 = DataPC_StreamedSounds<Lang>.forge (path from 0xAC7610,
//    StreamLangPath), slot 1 = StreamedSounds1 (never opened on PC). Each is opened by 0xAC7880
//    (StreamOpenSlot, thiscall(slots, slot, path)), which only writes slots->bf[slot] / slots->file[slot].
//  * Open by name (0xCDE730): the entry id is the hex number at the end of "<Language>_BAO_0x<id>"; localized =
//    the name's first 3 letters equal the current language code. Slot = localized ? 2 : mgr+0x8C (0).
//  * Lookup is by id only: BigFileFindId 0x509BD0 (cdecl(bf, id, u64* offset, u32* size) -> al), called from
//    StreamRequest 0xAC8740 (slot in ebp, stored at request+4) and StreamExists 0xAC7500.
//  * Read: StreamRead 0xAC84A0 takes the file handle as [mgr + 0xC + request.slot*4]; the slot is otherwise
//    only compared for equality (block cache), so extra slot numbers are safe.
// The DLL uses slots 3 (DLC common) and 4 (DLC language): on a base miss the lookup retries in the DLC forge
// and changes the request slot, and the read site maps slots 3/4 to the DLC file handles.
#include "dlc/streams.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstring>
#include <cstdio>

typedef uint8_t(__cdecl* FindIdFn)(void* bf, uint32_t id, uint64_t* off, uint32_t* size);
typedef int(__cdecl* DlcLookupFn)(int slot, void* bf, uint32_t id, uint64_t* off, uint32_t* size);

// Referenced from inline asm, so plain globals.
static void* g_dlcStreamFile[2];  // file handles for request slots 3 (common) and 4 (language)
static DlcLookupFn g_dlcLookupFn;

namespace {

struct StreamSlots {
  void* bf[3];
  void* file[3];
};
StreamSlots g_dlc;  // bf/file[0] = DLC common, [2] = DLC language (same slot numbers as the base manager)
void* g_mgr;
FindIdFn g_findId;
// Log each DLC hit and each language-forge miss once, at most kLogCap lines in all. Common-forge misses are not
// logged: the game probes the common forge before the language one for localized sounds.
constexpr int kLogCap = 40;
uint32_t g_logged[kLogCap];
int g_nLogged;
bool FirstLog(uint32_t key) {
  for (int i = 0; i < g_nLogged; i++)
    if (g_logged[i] == key) return false;
  if (g_nLogged >= kLogCap) return false;
  g_logged[g_nLogged++] = key;
  return true;
}

typedef void*(__thiscall* CtorFn)(void* self);
typedef void(__thiscall* OpenSlotFn)(void* slots, int slot, const char* path);
typedef void(__cdecl* LangPathFn)(char* out, int lang);
CtorFn g_ctor;

void OpenDlcSlot(int slot, const char* path) {
  if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) {
    Log("streams: %s not present", path);
    return;
  }
  ((OpenSlotFn)Sym("StreamOpenSlot"))(&g_dlc, slot, path);
  g_dlcStreamFile[slot == 2] = g_dlc.file[slot];
  Log("streams: mounted %s as slot %d: %s", path, slot == 2 ? 4 : 3, g_dlc.bf[slot] ? "ok" : "FAILED");
}

void* __fastcall StreamMgrCtorHook(void* self, void*) {
  void* r = g_ctor(self);
  g_mgr = self;
  if (!g_dlc.bf[0] && !g_dlc.bf[2]) {  // once per process (the manager is only rebuilt at shutdown)
    char lang[0x100] = "";
    ((LangPathFn)Sym("StreamLangPath"))(lang, 0);  // "DataPC_StreamedSounds<Lang>.forge"
    if (GetFileAttributesA(lang) == INVALID_FILE_ATTRIBUTES) Log("streams: %s not present, the game's voices in its language", lang);
    char* ext = strstr(lang, ".forge");
    OpenDlcSlot(0, "DataPC_StreamedSounds_dlc.forge");
    if (ext && ext - lang + sizeof "_dlc.forge" < sizeof lang) {
      strcpy(ext, "_dlc.forge");
      OpenDlcSlot(2, lang);
    }
  }
  return r;
}

const char* SlotName(int slot) { return slot == 2 ? "lang" : "common"; }

// Base lookup, then the DLC forge of the same kind. Returns the request slot to use, or -1 when not found.
int __cdecl DlcLookup(int slot, void* bf, uint32_t id, uint64_t* off, uint32_t* size) {
  if (g_findId(bf, id, off, size)) return slot;
  int k = slot == 2 ? 2 : 0;
  if (g_dlc.bf[k] && g_findId(g_dlc.bf[k], id, off, size)) {
    if (FirstLog(id ^ (k << 30))) Log("streams: %s BAO_0x%08x found in DLC (%u bytes)", SlotName(slot), id, *size);
    return k == 2 ? 4 : 3;
  }
  if (k == 2 && FirstLog(id | 0x80000000)) Log("streams: lang BAO_0x%08x not found (base + DLC)", id);
  return -1;
}

// Replaces `call BigFileFindId` in StreamRequest; the caller keeps the slot in ebp (stored at request+4 later).
__declspec(naked) void FindIdStub() {
  __asm {
    push dword ptr [esp + 16]  // size*
    push dword ptr [esp + 16]  // offset*
    push dword ptr [esp + 16]  // id
    push dword ptr [esp + 16]  // bf
    push ebp  // slot
    call dword ptr [g_dlcLookupFn]
    add esp, 20
    cmp eax, -1
    je miss
    mov ebp, eax
    mov eax, 1
    ret
  miss:
    xor eax, eax
    ret
  }
}

// Replaces `call BigFileFindId` in StreamExists (no slot change needed, the answer is only a bool).
uint8_t __cdecl ExistsHook(void* bf, uint32_t id, uint64_t* off, uint32_t* size) {
  int slot = g_mgr && bf == ((void**)g_mgr)[2] ? 2 : 0;
  return DlcLookup(slot, bf, id, off, size) >= 0;
}

// Replaces `mov ecx,[edi+4]; mov ecx,[eax+ecx*4+0xC]` in StreamRead (eax = manager, edi = request).
__declspec(naked) void ReadFileStub() {
  __asm {
    mov ecx, dword ptr [edi + 4]
    cmp ecx, 3
    jae dlc
    mov ecx, dword ptr [eax + ecx*4 + 0xC]
    ret
  dlc:
    mov ecx, dword ptr [g_dlcStreamFile + ecx*4 - 12]
    ret
  }
}

// First `call target` (E8) in [fn, fn+len).
uintptr_t FindCall(uintptr_t fn, size_t len, uintptr_t target) {
  for (uintptr_t p = fn; p + 5 <= fn + len; p++)
    if (*(uint8_t*)p == 0xE8 && p + 5 + *(int32_t*)(p + 1) == target) return p;
  return 0;
}

}  // namespace

void InstallStreamHooks() {
  uintptr_t ctor = Sym("StreamMgrCtor"), req = Sym("StreamRequest"), ex = Sym("StreamExists"), rd = Sym("StreamRead");
  g_findId = (FindIdFn)Sym("BigFileFindId");
  g_dlcLookupFn = &DlcLookup;
  uintptr_t reqCall = req ? FindCall(req, 0x100, (uintptr_t)g_findId) : 0;
  uintptr_t exCall = ex ? FindCall(ex, 0x40, (uintptr_t)g_findId) : 0;
  static const uint8_t kReadOps[] = {0x8B, 0x4F, 0x04, 0x8B, 0x4C, 0x88, 0x0C};
  uintptr_t rdSite = 0;
  for (uintptr_t p = rd; rd && p < rd + 0x30; p++)
    if (!memcmp((void*)p, kReadOps, sizeof kReadOps)) {
      rdSite = p;
      break;
    }
  if (!ctor || !g_findId || !reqCall || !exCall || !rdSite) {
    Log("streams: hooks NOT installed (ctor %x req %x exists %x read %x)", (unsigned)ctor, (unsigned)reqCall, (unsigned)exCall,
        (unsigned)rdSite);
    return;
  }
  static const uint8_t kCtorProlog[] = {0x6A, 0xFF, 0x68};
  if (memcmp((void*)ctor, kCtorProlog, 3) || !(g_ctor = (CtorFn)Detour(ctor, (void*)&StreamMgrCtorHook, 7, nullptr))) {
    Log("streams: ctor hook FAILED");
    return;
  }
  RedirectCall(reqCall, (void*)&FindIdStub);
  RedirectCall(exCall, (void*)&ExistsHook);
  uint8_t call[7] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
  *(int32_t*)(call + 1) = (int32_t)((uintptr_t)&ReadFileStub - (rdSite + 5));
  WriteMem(rdSite, call, sizeof call);
  Log("streams: hooks installed");
}
