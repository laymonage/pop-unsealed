// Our own addition: the pages of the main menu close at once (unsealed.ini [Menu] FastTransitions).
//
// Each page has a film with an opening, a part that repeats and an ending. When a line is chosen, the page's press handler calls
// MenuVideo_EndLoop (0x416710), which lets every film run on to its end, and the page's state waits until the film's "playing" flag is
// cleared by the event of the film (0x6C5770) before it goes on. PreGameMenuHandler: films at +0xAC, their flags at +0xF4, 18 each.
// Here the film is stopped instead, with the command that the start screen's state uses when it has to leave early (0x6CC572). The
// other stop (0x4163F0, command 5) is wrong here: its event also makes the menu forget the film.
#include "extras/menuspeed.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>

namespace {

constexpr uint32_t kPreGameClass = 0xe9095210;
constexpr int kFilms = 18;

uint8_t* PreGame() {
  void* menus = *(void**)Sym("g_MenuMgrPtr");
  return menus ? ((uint8_t*(__thiscall*)(void*, uint32_t))Sym("MenuFindHandler"))(menus, kPreGameClass) : nullptr;
}

typedef void(__thiscall* EndLoopFn)(void* movies);
EndLoopFn g_endLoop;
void __fastcall EndLoopHook(void* movies, void*) {
  uint8_t* pregame = PreGame();
  int stopped = 0;
  for (int i = 0; pregame && i < kFilms; i++) {
    void* film = *(void**)(pregame + 0xac + i * 4);
    if (!film || !*(uint32_t*)(pregame + 0xf4 + i * 4)) continue;
    ((void(__thiscall*)(void*, void*))Sym("MenuVideo_Stop"))(movies, film);
    stopped++;
  }
  if (!stopped) g_endLoop(movies);  // not a film of the main menu
}

}  // namespace

void InstallMenuSpeed() {
  if (!ConfigOn("Menu", "FastTransitions")) return;
  static const uint8_t kProlog[] = {0x51, 0x53, 0x55, 0x56, 0x8B, 0xF1};  // push ecx; push ebx; push ebp; push esi; mov esi, ecx
  if (Sym("MenuVideo_Stop") && Sym("MenuFindHandler") && Sym("g_MenuMgrPtr"))
    g_endLoop = (EndLoopFn)Detour(Sym("MenuVideo_EndLoop"), (void*)&EndLoopHook, sizeof kProlog, kProlog);
  Log("menu: fast transitions %s", g_endLoop ? "on" : "FAILED");
}
