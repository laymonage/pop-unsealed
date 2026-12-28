// The Xbox 360's notice about saving in the main menu. Our own fix, always on.
//
// The main menu's page still contains the console's "When the game is saving content, an icon will appear ...": a clip with a timeline of
// its own (page 1289d6a7 of MagmaCommon). It rests at frame 0, where it cannot be seen. Once it plays, it stops at frame 15, fully
// visible, and nothing in the exe knows it to close it again; the menu goes on working behind it. Seen once by a player; what started
// the clip is not known, so it is logged. Here it goes back to frame 0 as soon as it has left it; it can be seen from frame 4 on.
#include "extras/savenotice.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"

namespace {

constexpr uint32_t kPreGameClass = 0xe9095210, kMainMenuClass = 0x5bd7a72e;
constexpr uint32_t kNoticeLayer = 0x588eac9a, kNoticePage = 0x1289d6a7;

uint8_t* FindPage(void* menus, uint32_t classId) {
  return ((uint8_t*(__thiscall*)(void*, uint32_t))Sym("MenuFindHandler"))(menus, classId);
}

void KeepNoticeClosed(void* menus) {
  uint8_t* page = FindPage(menus, kMainMenuClass);
  uint8_t* model = page ? *(uint8_t**)(page + 0x74) : nullptr;
  uint8_t* menu = model ? *(uint8_t**)(model + 0x14) : nullptr;
  if (!menu) return;
  auto **layer = *(uint8_t***)(menu + 0x24), **end = *(uint8_t***)(menu + 0x28);
  while (layer < end && *(uint32_t*)(*layer + 4) != kNoticeLayer) layer++;
  if (layer >= end) return;
  uint8_t* notice = *(uint8_t**)(*layer + 0xc);
  uint8_t* clip = notice ? *(uint8_t**)(notice + 0x34) : nullptr;
  if (!clip || *(uint32_t*)(clip + 4) != kNoticePage) return;
  uint32_t& time = *(uint32_t*)(notice + 0x64);  // ms
  if (time < *(uint16_t*)(clip + 0x10)) return;  // still in frame 0
  static int logged;
  if (logged < 20) {
    logged++;
    uint8_t* pregame = FindPage(menus, kPreGameClass);
    Log("menu: the Xbox 360's saving notice had started, closed (clip %u ms, playing %u; menu %u ms, playing %u, %s)", time, notice[0x6c],
        *(uint32_t*)(menu + 0x34), menu[0x3c], pregame && *(uint8_t**)(pregame + 0x1b8) == page ? "open" : "not open");
  }
  time = 0;
  notice[0x6c] = 0;
}

typedef void(__thiscall* UpdateFn)(void* menus);
UpdateFn g_update;
void __fastcall UpdateHook(void* menus, void*) {
  KeepNoticeClosed(menus);
  g_update(menus);
}

}  // namespace

void InstallSaveNotice() {
  uintptr_t at = Sym("MenuMgr_Update");
  if (at && Sym("MenuFindHandler") && *(uint8_t*)at == 0xA1)  // mov eax, [address]
    g_update = (UpdateFn)Detour(at, (void*)&UpdateHook, 5, nullptr);
  Log("menu: saving notice of the Xbox 360: %s", g_update ? "kept closed" : "FAILED");
}
