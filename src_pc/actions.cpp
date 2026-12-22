// Action blocks and duel pack of the DLC's DLCBehaviorAddon objects (one per character: ids of the character entities, a
// DuelPackAddon, ActionBlocks). The title update adds the blocks to the characters' action kits. The addon class is opaque on PC, so
// nothing referenced the blocks (they were dropped after loading) and playing one of their actions did nothing. Here they are kept
// loaded with the DLC world, and an action id that a kit does not have is looked up in them; the ids are unique to the DLC.
#include "actions.h"
#include "engine.h"
#include "log.h"
#include "patch.h"

namespace {

struct Kept { const char* what; uint32_t id; bool block; void* handle; };
Kept g_kept[] = {
    {"Human_Fight_Addon", 0xb6d04430, true},
    {"Hunter", 0xb6d04432, true},
    {"BigDefense", 0xb6d04433, true},
    {"MourningKing_Addon", 0xb6d04434, true},
    {"MonsterX", 0xb6d04435, true},
    {"DuelPackAddon_Prince", kPrinceDuelPackAddon, false},  // the other packs are referenced by their characters
};

typedef void*(__thiscall* HandleByIdFn)(void* registry, uint32_t id, uint32_t flag);
typedef void(__thiscall* ReleaseFn)(void* slot);

void* Obj(const Kept& k) {
  auto* h = (const uint32_t*)k.handle;
  return h && (h[2] & 0x10000000) ? (void*)h[0] : nullptr;
}

// ActionKit::Find (0xA22A50). ActionBlock: +0x18 = {u32 id, Action*}[] sorted by id, +0x1c = count | capacity << 14.
typedef void*(__thiscall* FindFn)(void* kit, uint32_t id);
FindFn g_find;
void* __fastcall FindHook(void* kit, void*, uint32_t id) {
  void* r = g_find(kit, id);
  if (r || !id) return r;
  for (const Kept& k : g_kept) {
    auto* b = k.block ? (const uint8_t*)Obj(k) : nullptr;
    if (!b) continue;
    struct Entry { uint32_t id; void* action; };
    auto* e = *(const Entry* const*)(b + 0x18);
    uint32_t lo = 0, hi = *(const uint32_t*)(b + 0x1c) & 0x3fff;
    while (lo < hi) {
      uint32_t mid = (lo + hi) / 2;
      if (e[mid].id < id) lo = mid + 1; else hi = mid;
    }
    if (lo >= (*(const uint32_t*)(b + 0x1c) & 0x3fff) || e[lo].id != id) continue;
    static int n;
    if (n++ < 60) Log("actions: %08x found in block %s", id, k.what);
    return e[lo].action;
  }
  return nullptr;
}

}  // namespace

void HoldDlcActions() {
  for (Kept& k : g_kept)
    if (!k.handle) k.handle = ((HandleByIdFn)Sym("LoadedObj_GetHandleById"))((void*)Sym("g_LoadedObjRegistry"), k.id, 0);
}
void ReleaseDlcActions() {
  for (Kept& k : g_kept) {
    if (k.handle) ((ReleaseFn)Sym("Handle_Release"))(&k.handle);
    k.handle = nullptr;
  }
}
void InstallActionHooks() {
  g_find = (FindFn)Detour(Sym("ActionKit_Find"), (void*)&FindHook, 7, nullptr);
  Log("actions: lookup hook %s", g_find ? "ok" : "FAILED");
}
