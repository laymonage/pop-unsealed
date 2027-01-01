// Our own addition: the pages of the main menu close at once (unsealed.ini [Menu] FastTransitions=1) and open at once as well (=2).
//
// Each page has a film with an opening, a part that repeats and an ending. When a line is chosen, the page's press handler calls
// MenuVideo_EndLoop (0x416710), which lets every film run on to its end, and the page's state waits until the film's "playing" flag is
// cleared by the event of the film (0x6C5770) before it goes on. PreGameMenuHandler: films at +0xAC, their flags at +0xF4, 18 each.
// Here the film is stopped instead, with the command that the start screen's state uses when it has to leave early (0x6CC572). The
// other stop (0x4163F0, command 5) is wrong here: its event also makes the menu forget the film.
// No flash between two pages: a tick in which no film plays draws nothing, so the last picture is drawn again until the next film
// starts (the player keeps it; two films at once do not work, they are decoded into the same picture). And the old page is held still,
// because its closing animation begins almost white.
//
// Opening: a film knows the frames of its repeating part (movie +0x20 first, +0x24 last; the player jumps between them with BinkGoto),
// and is started with BinkGoto(film, 1): it is started at the repeating part instead. The page itself, its text and lines, is an
// animation of its own (menu +0x34 time, +0x3C playing) that stops itself when it is open, and takes no input before. It is advanced
// frame by frame up to there within one tick, so that everything on its timeline happens as usual.
#include "extras/menuspeed.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {

constexpr uint32_t kPreGameClass = 0xe9095210;
constexpr int kFilms = 18;

uint8_t* FindMenu(uint32_t classId) {
  void* menus = *(void**)Sym("g_MenuMgrPtr");
  return menus ? ((uint8_t*(__thiscall*)(void*, uint32_t))Sym("MenuFindHandler"))(menus, classId) : nullptr;
}
uint8_t* PreGame() { return FindMenu(kPreGameClass); }

uint8_t* PageMenu(uint8_t* pregame) {  // of the page that is open
  uint8_t* page = pregame ? *(uint8_t**)(pregame + 0x1b8) : nullptr;
  uint8_t* model = page ? *(uint8_t**)(page + 0x74) : nullptr;
  return model ? *(uint8_t**)(model + 0x14) : nullptr;
}

typedef void(__thiscall* MoviesFn)(uint8_t* movies);
MoviesFn g_endLoop, g_update;
uint8_t* g_drawPending;  // the player's flag: nothing drawn yet in this tick
void* g_left;            // film of the page that closes
DWORD g_leftAt;
uint8_t* g_closing;  // menu of that page, and its time then
uint32_t g_closingTime;

// A page that closes jumps to its closing animation, whose first frame is almost white already.
typedef void(__thiscall* SetTimeFn)(uint8_t* menu, uint32_t ms, int a, int b);
SetTimeFn g_setTime;
void __fastcall SetTimeHook(uint8_t* menu, void*, uint32_t ms, int a, int b) {
  if (menu == g_closing) {
    if (ms > g_closingTime) return;
    g_closing = nullptr;  // opened again
  }
  g_setTime(menu, ms, a, b);
}

uint8_t* g_held;  // menu of the page that is open and at rest, and its time
uint32_t g_heldTime;

void __fastcall EndLoopHook(uint8_t* movies, void*) {
  uint8_t* pregame = PreGame();
  bool found = false;
  for (int i = 0; pregame && i < kFilms; i++) {
    void* film = *(void**)(pregame + 0xac + i * 4);
    if (!film || !*(uint32_t*)(pregame + 0xf4 + i * 4)) continue;
    ((void(__thiscall*)(void*, void*))Sym("MenuVideo_Stop"))(movies, film);
    found = true;
    if (i == 0) continue;  // the loading screen: no page follows
    g_left = film;
    g_leftAt = GetTickCount();
    g_closing = PageMenu(pregame);
    if (!g_closing) continue;
    g_closingTime = *(uint32_t*)(g_closing + 0x34);
    if (g_closing != g_held || g_closingTime <= g_heldTime) continue;
    g_setTime(g_closing, g_heldTime, 1, 0);  // "Back" jumps before it ends the film, a chosen line after it
    g_closingTime = g_heldTime;
  }
  if (!found) g_endLoop(movies);  // not a film of the main menu
}

// Draws the picture of the film that was stopped as long as no other film is there.
void __fastcall UpdateHook(uint8_t* movies, void*) {
  g_update(movies);
  if (!g_left || !*g_drawPending) return;
  uint8_t* pregame = PreGame();
  bool loaded = false;
  for (int i = 0; pregame && i < kFilms; i++) loaded |= *(void**)(pregame + 0xac + i * 4) == g_left;
  uint8_t* movie = loaded ? *(uint8_t**)((uint8_t*)g_left + 4) : nullptr;
  if (!movie || GetTickCount() - g_leftAt > 1000) {
    g_left = nullptr;
    return;
  }
  ((void(__thiscall*)(uint8_t*, uint8_t*))Sym("Movies_Draw"))(movies, movie);
}

// The player's update begins with `mov byte ptr [flag], 1`.
bool FindDrawFlag() {
  auto* code = (uint8_t*)Sym("Movies_Update");
  for (int i = 0; code && i < 0x20; i++)
    if (code[i] == 0xC6 && code[i + 1] == 0x05 && code[i + 6] == 1) {
      g_drawPending = *(uint8_t**)(code + i + 2);
      return true;
    }
  return false;
}

// ---- opening ----
// In Movie_Start (0x4A55D0), instead of BinkGoto(film, 1, 1); esi = movie. Only the films of the menu have a repeating part.
void* g_binkGoto;
__declspec(naked) void StartAtLoop() {
  __asm {
    mov eax, [esi + 20h]
    cmp eax, 1
    jbe go
    cmp eax, [esi + 24h]
    jae go
    mov [esp + 8], eax
  go:
    jmp dword ptr [g_binkGoto]
  }
}

bool PatchFilmStart() {
  uintptr_t at = Sym("Movie_Start");
  if (!at) return false;
  // push 1; push 1; push eax; mov byte ptr [esi+2Ah], 0; mov byte ptr [esi+2Bh], 0; call dword ptr [BinkGoto]
  static const uint8_t kCall[] = {0x6A, 0x01, 0x6A, 0x01, 0x50, 0xC6, 0x46, 0x2A, 0x00, 0xC6, 0x46, 0x2B, 0x00, 0xFF, 0x15};
  int i = 0;  // at +0x36 on Steam, +0x30 on GOG
  while (i < 0x60 && memcmp((void*)(at + i), kCall, sizeof kCall)) i++;
  if (i == 0x60) return false;
  at += i + sizeof kCall - 2;
  g_binkGoto = **(void***)(at + 2);
  uint8_t call[6] = {0xE8, 0, 0, 0, 0, 0x90};
  int32_t rel = (int32_t)((uintptr_t)&StartAtLoop - (at + 5));
  memcpy(call + 1, &rel, 4);
  WriteMem(at, call, sizeof call);
  return true;
}

// The mouse: the start screen acts when its button goes down, the lines of a page when it comes up, whether it went down on them or not.
// So one click on "Press any key" also chose the line under the pointer. The release of a button that was down when the page
// opened is left out. The game can hand one release to several menus, so it is only forgotten at the next press.
typedef bool(__thiscall* MouseButtonFn)(void* lines, uint32_t* event);  // event[0]: 1 = left button, 2 = right
MouseButtonFn g_mousePress, g_mouseRelease;
uint32_t g_mouseDown, g_mouseIgnored;
bool __fastcall MousePressHook(void* lines, void*, uint32_t* event) {
  g_mouseDown |= event[0];
  g_mouseIgnored &= ~event[0];
  return g_mousePress(lines, event);
}
bool __fastcall MouseReleaseHook(void* lines, void*, uint32_t* event) {
  g_mouseDown &= ~event[0];
  event[0] &= ~g_mouseIgnored;
  return event[0] && g_mouseRelease(lines, event);
}

bool HookMouse() {
  uintptr_t press = Sym("Menu_MousePress"), release = Sym("Menu_MouseRelease");
  static const uint8_t kProlog[] = {0x6A, 0xFF, 0x68};  // push -1; push handler (differs between the builds)
  constexpr size_t kStolen = 7;
  for (uintptr_t at : {press, release})
    if (!at || memcmp((void*)at, kProlog, sizeof kProlog)) return false;
  g_mousePress = (MouseButtonFn)Detour(press, (void*)&MousePressHook, kStolen, nullptr);
  g_mouseRelease = (MouseButtonFn)Detour(release, (void*)&MouseReleaseHook, kStolen, nullptr);
  return true;
}

constexpr uint32_t kDlcPageClass = 0x35f0eb94, kDlcPageOpen = 45;  // Bonus content: has no stop of its own, see bonus.cpp
constexpr int kMaxFrames = 300;                                    // no page takes longer to open: 210 on the start screen, else 45 or 60

typedef void(__thiscall* AdvanceFn)(uint8_t* menu, uint32_t ms);
AdvanceFn g_advance;
bool g_openFast;
void __fastcall AdvanceHook(uint8_t* menu, void*, uint32_t ms) {
  static uint8_t* last;  // the open page's menu and its time
  static uint32_t lastTime;
  uint8_t* pregame = PreGame();
  bool open = PageMenu(pregame) == menu;
  g_advance(menu, open && menu == g_closing ? 0 : ms);
  if (open && !menu[0x3c]) g_held = menu, g_heldTime = *(uint32_t*)(menu + 0x34);
  if (!open || !g_openFast) return;
  uint8_t* page = *(uint8_t**)(pregame + 0x1b8);
  uint32_t &time = *(uint32_t*)(menu + 0x34), frame = *(uint16_t*)(menu + 0x10);
  if (frame && (menu != last || (time < lastTime && time < 15 * frame))) {  // it has just been opened
    uint32_t end = page == FindMenu(kDlcPageClass) ? kDlcPageOpen : ~0u;
    int n = 0;
    while (n < kMaxFrames && menu[0x3c] && time / frame < end) g_advance(menu, frame), n++;
    // The button that opened it may still be down. Some pages act when it is released: forget it (0xAB8E40 takes only the release of
    // the button remembered here). Without this the Enter of the start screen also chose New game.
    *(int*)(*(uint8_t**)Sym("g_MenuMgrPtr") + 0x94) = -1;
    g_mouseIgnored = g_mouseDown;
  }
  last = menu;
  lastTime = time;
}

}  // namespace

void InstallMenuSpeed() {
  char value[8];
  ConfigText("Menu", "FastTransitions", value, sizeof value);
  int level = atoi(value);
  if (level < 1) return;
  static const uint8_t kProlog[] = {0x51, 0x53, 0x55, 0x56, 0x8B, 0xF1};  // push ecx; push ebx; push ebp; push esi; mov esi, ecx
  static const uint8_t kAdvance[] = {0x51, 0x53, 0x55, 0x8B, 0xD9};       // push ecx; push ebx; push ebp; mov ebx, ecx
  static const uint8_t kUpdate[] = {0x51, 0x55, 0x56, 0x8B, 0xF1};        // push ecx; push ebp; push esi; mov esi, ecx
  static const char* const kNeeded[] = {"MenuVideo_Stop", "MenuVideo_EndLoop", "Movies_Update",   "Movies_Draw",
                                        "Menu_Advance",   "Menu_SetTime",      "MenuFindHandler", "g_MenuMgrPtr"};
  for (const char* name : kNeeded)
    if (!Sym(name)) {
      Log("menu: fast transitions FAILED, no %s", name);
      return;
    }
  g_advance = (AdvanceFn)Detour(Sym("Menu_Advance"), (void*)&AdvanceHook, sizeof kAdvance, kAdvance);
  static const uint8_t kSetTime[] = {0x8B, 0x44, 0x24, 0x04, 0x53};  // mov eax, [esp+4]; push ebx
  if (g_advance) g_setTime = (SetTimeFn)Detour(Sym("Menu_SetTime"), (void*)&SetTimeHook, sizeof kSetTime, kSetTime);
  if (g_setTime && FindDrawFlag()) g_update = (MoviesFn)Detour(Sym("Movies_Update"), (void*)&UpdateHook, sizeof kUpdate, kUpdate);
  if (g_update) g_endLoop = (MoviesFn)Detour(Sym("MenuVideo_EndLoop"), (void*)&EndLoopHook, sizeof kProlog, kProlog);
  if (level > 1 && g_endLoop) g_openFast = HookMouse() && PatchFilmStart();
  Log("menu: fast transitions %s, pages open at once: %s", g_endLoop ? "on" : "FAILED", g_openFast ? "on" : level > 1 ? "FAILED" : "off");
}
