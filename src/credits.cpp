// The Epilogue's own credits (DLCCreditsAddon e77f4b5e): four Credit objects. The TU's credits page takes its list from the addon when there is
// one (82671728), otherwise from the CreditManager. PC's page always reads the manager's array, and only in 0x6E6630, which fills the next line:
// the array is exchanged during that call. The addon and its credits are kept loaded by graphs.cpp.
#include "credits.h"
#include "classes.h"
#include "dlcworld.h"
#include "duel.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>
#include <cstring>

namespace {

constexpr uint32_t kAddon = 0xe77f4b5e;
constexpr uint32_t kMax = 8;
struct PArray {
  void** data;
  uint32_t packed;
};  // count | capacity << 14
uint8_t** g_manager;

// The engine reads an entry as handle -> object.
struct Handle {
  void* obj;
  uint32_t pad;
  uint32_t flags;
};
Handle g_handles[kMax];
void* g_list[kMax];

// Only for the credits after the ending. PopCreditsClip marks the page (+0x9c, 0x6C2590) before it opens it; Extras > Credits in the main menu
// does not and stays the main game's.
bool g_testMenu;  // UNSEALED_TEST_CREDITS=1: there too, to look at the list quickly
uint32_t EpilogueCredits(const uint8_t* page) {
  void* addon = (page[0x9c] || g_testMenu) && EpilogueActive() ? DuelObjById(kAddon) : nullptr;
  if (!addon) return 0;
  uint32_t len = 0, n = 0;
  const uint8_t* b = DlcOpaqueBlob(addon, &len);  // u32 count, ids
  if (!b || len < 4) return 0;
  memcpy(&n, b, 4);
  if (!n || n > kMax || len < 4 + 4 * n) return 0;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t id;
    memcpy(&id, b + 4 + 4 * i, 4);
    void* credit = DuelObjById(id);
    if (!credit) {
      static bool logged;
      if (!logged) Log("credits: %08x is not loaded, the main game's list stays", id);
      logged = true;
      return 0;
    }
    g_handles[i] = {credit, 0, 0x10000001};
    g_list[i] = &g_handles[i];
  }
  return n;
}

typedef void(__thiscall* FillFn)(void* page, void* left, void* right);
FillFn g_fill;
void __fastcall FillHook(uint8_t* page, void*, void* left, void* right) {
  uint32_t n = *g_manager ? EpilogueCredits(page) : 0;
  static uint32_t last = ~0u;
  if (n != last) Log("credits: %s", n ? "the Epilogue's list" : "the main game's list");
  last = n;
  if (!n) return g_fill(page, left, right);
  auto* a = (PArray*)(*g_manager + 8);
  PArray saved = *a;
  *a = {g_list, n | n << 14};
  g_fill(page, left, right);
  *a = saved;
}

// The page's next phase (+0x98): -1 just opened, 0 the main game's leading names, 1 the list, 2 the end. The TU (8267F768) leaves out phase 0 when
// it has the addon: the same steps as from 0 to 1, and the first page of the list, which the update asks for otherwise.
typedef void(__thiscall* PageFn)(uint8_t* page);
PageFn g_next;
void __fastcall NextHook(uint8_t* page, void*) {
  auto& phase = *(int*)(page + 0x98);
  bool skip = phase == -1 && !page[0x9e] && EpilogueCredits(page);
  if (skip) phase = 0;
  g_next(page);
  if (skip) ((PageFn)Sym("CreditsPage_Flip"))(page);
}

}  // namespace

void InstallCreditsHook() {
  g_testMenu = GetEnvironmentVariableA("UNSEALED_TEST_CREDITS", nullptr, 0) != 0;
  static const uint8_t kExpect[] = {0x83, 0xEC, 0x20, 0x53, 0x8B, 0x5C, 0x24, 0x28};  // sub esp, 0x20; push ebx; mov ebx, [esp+0x28]
  auto* f = (uint8_t*)Sym("CreditsPage_Fill");
  if (f[0x27] != 0x8B || f[0x28] != 0x2D) {
    Log("credits: unexpected code");
    return;
  }  // mov ebp, [CreditManager]
  g_manager = *(uint8_t***)(f + 0x29);
  g_fill = (FillFn)Detour((uintptr_t)f, (void*)&FillHook, sizeof kExpect, kExpect);
  static const uint8_t kNext[] = {0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x98, 0x00, 0x00, 0x00};  // push esi; mov esi, ecx; mov eax, [esi+0x98]
  if (g_fill) g_next = (PageFn)Detour(Sym("CreditsPage_NextPhase"), (void*)&NextHook, sizeof kNext, kNext);
  Log("credits hooks: %s", g_fill && g_next ? "ok" : "FAIL");
}
