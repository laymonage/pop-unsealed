// "Bonus content" menu, as the title update has it on the Xbox (TU 0x82672890 main menu entries, 0x826BB2A0 page,
// 0x8264CF68.. front-end states, 0x826BBD88 pop-up).
//
//   main menu: New game, Load game, Options, [Bonus content], Extras, Quit
//   -> Bonus content page, one line per DLC (only the Epilogue exists)
//   -> pop-up "Select between the two following options ..." with New game / Load game (or a spoiler warning, see ShowPopup)
//   -> New game: loading screen, Epilogue started; Load game: the Load page with the Epilogue's saves.
//
// The PC game ships the page (menu data MagmaPregame_MGB) and an empty handler for it, DownloadableContentMenuHandler_m, but
// no menu entry, no state in the front-end state machine and nothing that fills the page. We
//  * append an entry to the main menu's list and shift the labels, and map the list index to the item numbers the main menu
//    state knows (0 New, 1 Load, 2 Options, 3 Extras; the list row "Quit" is number 4 in the press handler);
//  * reuse the Extras state for the page: the state gets its page by class id, so the two ids in its enter and exit functions
//    are switched, and its update is ours while the page is open;
//  * go through the main menu state for New / Load, which knows both transitions, without showing the menu (g_pending);
//  * do the same for Back on the Load page with the Epilogue's saves, which leads to the Bonus content page (TU 0x8264C548).
// unsealed.ini [Menu] EpilogueSaves=1 presses the buttons for the player: start screen, then the main menu's Load game with the Epilogue
// selected (g_shortcut).
//
// Selecting New game or Load game in the main menu selects the base game again. SelectGame (dlcworld.cpp) does the switch.
//
// The game keeps the saves of both games in one folder. The area code in the header of a save (offset 0x2043, "<hash>.X05")
// tells them apart: X00..X0B are the Epilogue. The save list only gets the saves of the selected game.
#include "ui/bonus.h"
#include "core/config.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "ui/hints.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cwchar>

namespace {

constexpr uint32_t kPreGameClass = 0xe9095210, kStartScreenClass = 0x3d86ec61, kMainMenuClass = 0x5bd7a72e, kExtrasClass = 0x34d308b3,
                   kDlcPageClass = 0x35f0eb94;
constexpr uint32_t kDomain = 0xbaef29d8;                                                  // LocMagmaPregame
constexpr uint32_t kList = 0x0d88dcda, kSelectText = 0x86c5dd9f, kBackText = 0x1fcc8c25;  // widgets of the page
// Text keys {domain, crc32(name)}; the last ones are answered by DlcUiText.
struct Key {
  uint32_t domain, crc;
};
const Key kNew = {kDomain, 0xd16ddcb9}, kLoad = {kDomain, 0x00c9a377}, kExtras = {kDomain, 0x45312201}, kQuit = {kDomain, 0xd45aaa9e};
const Key kSelect = {kDomain, 0x2858ad10}, kBack = {kDomain, 0xfa3ebc3c};
const Key kBonus = {kDomain, kTextBonusContent}, kChoose = {kDomain, kTextNewOrLoad};
const Key kSpoilers = {kDomain, kTextSpoilers}, kCancel = {kDomain, 0x35bc82a2};

enum { kEventExtras = 10, kEventMain = 7, kEventStartScreen = 2, kEventLoadPage = 8, kEventLoading = 11 };
enum Choice { kNone, kNewGame, kLoadGame, kBonusPage };
constexpr int kBonusItem = 5;

// ---- engine calls ----
typedef uint8_t*(__thiscall* FindMenuFn)(void* unused, uint32_t classId);
uint8_t* Page(uint32_t classId) { return ((FindMenuFn)Sym("MenuFindHandler"))(*(void**)Sym("g_MenuMgrPtr"), classId); }
void Post(uint8_t* state, int ev) { ((void(__thiscall*)(void*, int))Sym("StateMachine_PostEvent"))(*(void**)(state + 4), ev); }
uint8_t* PreGame(uint8_t* state) { return *(uint8_t**)(state + 0xc); }
uint8_t*& ActivePage(uint8_t* pregame) { return *(uint8_t**)(pregame + 0x1b8); }
// The background film of a page repeats until this is called; the film of the next page queued without it stalls the game.
void EndFilmLoop() {
  auto* host = *(uint8_t**)Sym("g_MovieHostPtr");
  void* film = host ? *(void**)(host + 0x28) : nullptr;
  if (film) ((void(__thiscall*)(void*))Sym("MenuVideo_EndLoop"))(film);
}
bool Pressed(int action, void* event) {
  void* in = *(void**)Sym("g_InputMgrPtr");
  return in && ((uint8_t(__thiscall*)(void*, int, void*))(*(void***)in)[0x14 / 4])(in, action, event);
}
void* ListItem(void* list, int i) { return ((void*(__thiscall*)(void*, int))Sym("List_ItemAt"))(list, i); }
void SetItemText(void* item, Key k) { ((void(__cdecl*)(void*, Key))Sym("ListItem_SetText"))(item, k); }
void AddItem(void* list, const wchar_t* text) {
  struct WStr {
    void* alloc;
    union {
      wchar_t buf[8];
      const wchar_t* ptr;
    };
    uint32_t size, cap;
  } s = {};
  s.ptr = text;
  s.size = (uint32_t)wcslen(text);
  s.cap = s.size < 8 ? 8 : s.size;                                                 // from 8 on the pointer is used
  ((void(__thiscall*)(void*, const void*, int))Sym("List_AddItem"))(list, &s, 0);  // copies the text
}
int ListCount(void* list) { return (int)((*(uint8_t**)((uint8_t*)list + 0x84) - *(uint8_t**)((uint8_t*)list + 0x80)) / 0x54); }

// Menu (page +0x74 -> model +0x14 -> menu): +0x10 u16 ms per frame, +0x34 time, +0x3C playing.
uint32_t Frame(uint8_t* menu) { return *(uint32_t*)(menu + 0x34) / *(uint16_t*)(menu + 0x10); }
void PlayFrom(uint8_t* menu, int frame, bool play) { ((void(__thiscall*)(void*, int, int))Sym("Menu_PlayTo"))(menu, frame, play); }
void SetPlaying(uint8_t* menu, bool on) { ((void(__thiscall*)(void*, int, int))(*(void***)menu)[0x1c / 4])(menu, on, 0); }
constexpr uint32_t kHoldFrame = 45;

// ---- state ----
Choice g_pending;    // New / Load chosen in the pop-up, or Back to the page: carried out by the main menu state
bool g_mainSkipped;  // main menu state entered without its page
bool g_popup;        // the pop-up is open
int g_choice = -1;   // result of the pop-up
int g_wait;
bool g_shortcut;                // go to the Epilogue's saves at the next main menu
bool g_shortcutPress;           // Load game was pressed by us
uintptr_t g_enterId, g_exitId;  // class id operands in the Extras state

void SetExtrasPage(uint32_t classId) {
  WriteMem(g_enterId, &classId, 4);
  WriteMem(g_exitId, &classId, 4);
}

// The menu package lists the pages it loads and unloads (0xABB8C0, 0xABB950). The Bonus content page is not in the list, so it
// is loaded and unloaded together with the main menu page. Handler: +0x65 load count, +0x70 package, slots 0x34 load, 0x3C unload.
bool PatchPage();
typedef void(__thiscall* PageFn)(uint8_t* page);
PageFn g_mainUnload;
void __fastcall MainUnloadHook(uint8_t* main, void*) {
  g_mainUnload(main);
  uint8_t* page = Page(kDlcPageClass);
  if (!page || !page[0x65]) return;
  page[0x65] = 0;
  ((PageFn)(*(void***)page)[0x3c / 4])(page);
  *(void**)(page + 0x70) = nullptr;
  Log("bonus: page unloaded");
}

void LoadPageWith(uint8_t* main) {
  uint8_t* page = Page(kDlcPageClass);
  if (!page || page[0x65] || !PatchPage()) return;
  if (!g_mainUnload) {
    void** slot = *(void***)main + 0x3c / 4;
    void* hook = (void*)&MainUnloadHook;
    g_mainUnload = (PageFn)*slot;
    WriteMem((uintptr_t)slot, &hook, 4);
  }
  page[0x65] = 1;
  *(void**)(page + 0x70) = *(void**)(main + 0x70);
  ((PageFn)(*(void***)page)[0x34 / 4])(page);
}

// ---- main menu entry ----
typedef uint8_t(__thiscall* BindFn)(uint8_t* model, void* arg);
BindFn g_mainBind;
uint8_t __fastcall MainBindHook(uint8_t* model, void*, uint8_t* arg) {  // arg = the page handler
  uint8_t r = g_mainBind(model, arg);
  void* list = r ? *(void**)(model + 0x50) : nullptr;
  if (!list) return r;
  if (ListCount(list) != 5) {
    Log("bonus: main menu has %d entries, not 5: left alone", ListCount(list));
    return r;
  }
  LoadPageWith(arg);
  if (!PatchPage()) return r;
  AddItem(list, L"Bonus Content");
  SetItemText(ListItem(list, 3), kBonus);
  SetItemText(ListItem(list, 4), kExtras);
  SetItemText(ListItem(list, 5), kQuit);
  Log("bonus: main menu entry added");
  return r;
}

// Replaces `movsx eax, word ptr [eax+0B8h]` (selected row) in the main menu's press handler; edi = page. A number above 4 makes
// the handler keep page+0x9C as it is.
__declspec(naked) void MapRow() {
  __asm {
    movsx eax, word ptr [eax + 0B8h]
    cmp eax, 3
    jl done
    jne shift
    mov dword ptr [edi + 9Ch], 5
    mov eax, 63h
    ret
  shift:
    dec eax
  done:
    ret
  }
}

bool PatchMainMenu() {
  uintptr_t press = Sym("MainMenu_Activate");
  static const uint8_t kRow[] = {0x0F, 0xBF, 0x80, 0xB8, 0x00, 0x00, 0x00};
  uintptr_t at = press + 0x6b;
  if (!press || memcmp((void*)at, kRow, sizeof kRow)) return false;
  // The model's vtable: the press handler is slot 0x3C, the function that fills the menu slot 0x60.
  Section rd = ExeSection(".rdata");
  uintptr_t slot = 0;
  for (uintptr_t p = rd.start; p + 0x28 <= rd.end; p += 4)
    if (*(uint32_t*)p == press) {
      if (slot) return false;
      slot = p + 0x24;
    }
  Section text = ExeSection(".text");
  if (!slot || *(uintptr_t*)slot < text.start || *(uintptr_t*)slot >= text.end) return false;
  g_mainBind = *(BindFn*)slot;
  void* hook = (void*)&MainBindHook;
  WriteMem(slot, &hook, 4);
  uint8_t code[7] = {0xE8, 0, 0, 0, 0, 0x90, 0x90};
  int32_t rel = (int32_t)((uintptr_t)&MapRow - (at + 5));
  memcpy(code + 1, &rel, 4);
  WriteMem(at, code, sizeof code);
  return true;
}

// ---- the Bonus content page ----
// Handler: +0x74 model, +0xA0 u16 frame where the closing animation starts, +0xA2 pressed, +0xA4 item. Model: +0x14 menu,
// +0x50 (free) the list.
uint8_t __fastcall PageBind(uint8_t* model, void*, void* arg) {
  uint8_t r = ((BindFn)Sym("MenuModel_Bind"))(model, arg);
  if (!r) {
    Log("bonus: page NOT bound");
    return r;
  }
  void* menu = *(void**)(model + 0x14);
  auto setText = (void(__cdecl*)(void*, uint32_t, Key))Sym("MenuText_Set");
  ((void(__cdecl*)(void*, Key))Sym("MenuText_SetTitle"))(menu, kBonus);
  setText(menu, kSelectText, kSelect);
  setText(menu, kBackText, kBack);
  auto* widget = ((uint8_t*(__cdecl*)(void*, uint32_t))Sym("Menu_FindWidget"))(menu, kList);
  void* content = widget ? *(void**)(widget + 0xc) : nullptr;
  void* list = content ? ((void*(__thiscall*)(void*, void*))(*(void***)content)[2])(content, *(void**)Sym("g_MagmaListType")) : nullptr;
  *(void**)(model + 0x50) = list;
  if (!list) {
    Log("bonus: page has no list (widget %p)", widget);
    return r;
  }
  widget[0x20] |= 1;
  int before = ListCount(list);
  if (!before) AddItem(list, EpilogueWord());  // not by key: ListItem_SetText only knows rows like those of the main menu
  if (ListCount(list) > 0) {
    // The rows are those of the Load page: children 5..7 are its text columns (area, date, time). One is enough here.
    auto* row = (uint8_t*)ListItem(list, 0);
    auto** child = *(uint8_t***)(row + 0x24);
    int n = child ? (int)(*(uint8_t***)(row + 0x28) - child) : 0;
    for (int i = 6; i <= 7 && i < n; i++) child[i][0x20] &= ~1;  // visible
  }
  ((void(__thiscall*)(void*, uint32_t, int))Sym("Menu_SelectFirst"))(menu, 0, 0);
  Log("bonus: page bound, list %p had %d rows, now %d", list, before, ListCount(list));
  return r;
}

// The mouse cursor: the other pages attach it when they open and detach it when they close.
typedef void(__thiscall* OpenCloseFn)(uint8_t* model, void* arg);
OpenCloseFn g_pageOpen, g_pageClose;
void __fastcall PageOpen(uint8_t* model, void*, void* arg) {
  ((void(__thiscall*)(void*))Sym("MenuModel_AttachCursor"))(model);
  g_pageOpen(model, arg);
}
void __fastcall PageClose(uint8_t* model, void*, void* arg) {
  ((void(__thiscall*)(void*))Sym("MenuModel_DetachCursor"))(model);
  g_pageClose(model, arg);
}

// The pop-up is the game's own, and so is its input: Space and Enter take the line that has the focus, a click takes that line, Esc
// (button B) takes the second line. As in the title update (0x826BBD88) there are three versions of it:
//   an Epilogue save exists:           "Select between ..."   A New game, X Load game
//   none, main game completed:         "Select between ..."   A New game, B Cancel
//   none, main game not completed:     spoiler warning        A New game, B Cancel
// The PC pop-up only knows A and B, so for the first one the second line gets the icon of X, X on a gamepad is reported as A, and B
// answers Cancel although the second line is Load game.
constexpr uint32_t kPopupClass = 0x8d2ace5e;
enum { kButtonA, kButtonX, kButtonY, kButtonB };
bool g_canLoad;   // the second line is Load game
bool g_xDown;     // X is held
int g_keyAnswer;  // X or B was released at g_keyTime: the answer, whichever line has the focus
DWORD g_keyTime;
void SetKeyAnswer(Choice c) {
  g_keyAnswer = c;
  g_keyTime = GetTickCount();
}

typedef uint32_t(__thiscall* InputFn)(void* device, int button, int context);
InputFn g_inputPressed, g_inputReleased;
uint32_t __fastcall InputPressedHook(void* device, void*, int button, int context) {
  uint32_t r = g_inputPressed(device, button, context);
  if (!g_popup || !g_canLoad || button != kButtonA || (r & 0xff) || g_xDown) return r;
  if (!(g_inputPressed(device, kButtonX, context) & 0xff)) return r;
  g_xDown = true;
  return 1;
}
uint32_t __fastcall InputReleasedHook(void* device, void*, int button, int context) {
  if (!g_xDown || button != kButtonA) {
    uint32_t r = g_inputReleased(device, button, context);
    if (g_popup && button == kButtonB && (r & 0xff)) SetKeyAnswer(kNone);
    return r;
  }
  if (!(g_inputReleased(device, kButtonX, context) & 0xff)) return 0;
  g_xDown = false;
  SetKeyAnswer(kLoadGame);
  // The menus only pass on the release of the button they remember as held, and have forgotten this one: A is not down on the device.
  *(int*)(*(uint8_t**)Sym("g_MenuMgrPtr") + 0x94) = kButtonA;
  return 1;
}
void HookMenuInput() {
  uintptr_t read = Sym("Menu_ReadInput");
  if (!read || *(uint8_t*)(read + 0x11e) != 0xE8 || *(uint8_t*)(read + 0x1a7) != 0xE8) {
    Log("bonus: menu input NOT recognised, no X button in the pop-up");
    return;
  }
  g_inputPressed = (InputFn)RedirectCall(read + 0x11e, (void*)&InputPressedHook);
  g_inputReleased = (InputFn)RedirectCall(read + 0x1a7, (void*)&InputReleasedHook);
}

// Icon of the second line: child 0 of the button's menu; its content (+0xC) draws the MapSpec at +0x18.
void*& IconSpec(uint8_t* content) { return *(void**)(content + 0x18); }
uint8_t* g_icon;  // content changed for our pop-up; the game uses the same pop-up for its own questions
void* g_iconBefore;

void* FindMapSpec(void* package, const char* name) {
  return ((void*(__cdecl*)(void*, const char*))Sym("Magma_FindMapSpec"))(package, name);
}

// The loaded package that has the MapSpec `spec` (packages: +0x20 begin, +0x24 end of the pointers to their objects), found through the
// registered menu pages (handles; page +0x74 model, +0x10 package).
void* PackageOf(void* spec) {
  auto* pages = *(uint8_t**)Sym("g_MenuPagesPtr");
  auto** handle = *(uint32_t***)(pages + 0x14);
  for (int i = 0, n = *(uint32_t*)(pages + 0x18) & 0x3fff; i < n; i++) {
    if (!handle[i] || !(handle[i][2] & 0x10000000) || !handle[i][0]) continue;
    auto* model = *(uint8_t**)(handle[i][0] + 0x74);
    auto* package = model ? *(uint8_t**)(model + 0x10) : nullptr;
    if (!package) continue;
    for (void** p = *(void***)(package + 0x20); p < *(void***)(package + 0x24); p++)
      if (*p == spec) return package;
  }
  return nullptr;
}

void RestoreIcon() {
  if (g_icon) IconSpec(g_icon) = g_iconBefore;
  g_icon = nullptr;
}

void ShowLoadIcon() {
  uint8_t* page = Page(kPopupClass);
  auto* model = page ? *(uint8_t**)(page + 0x74) : nullptr;
  auto* button = model ? *(uint8_t**)(model + 0x2c) : nullptr;
  auto* content = button ? *(uint8_t**)(button + 0xc) : nullptr;
  auto* state = content ? ((uint8_t*(__thiscall*)(void*, int))(*(void***)content)[0x48 / 4])(content, 0) : nullptr;
  auto* menu = state ? *(uint8_t**)(state + 8) : nullptr;
  auto** child = menu ? *(uint8_t***)(menu + 0x24) : nullptr;
  auto* icon = child && child != *(uint8_t***)(menu + 0x28) ? *(uint8_t**)(child[0] + 0xc) : nullptr;
  void* package = icon ? PackageOf(IconSpec(icon)) : nullptr;
  void* spec = package ? FindMapSpec(package, "PC_button_x_MapSpec") : nullptr;
  if (!spec) {
    Log("bonus: icon of button X NOT found (icon %p, package %p)", icon, package);
    return;
  }
  g_icon = icon;
  g_iconBefore = IconSpec(icon);
  IconSpec(icon) = spec;
}

void PopupClosed() {
  g_popup = false;
  g_xDown = false;
}

PageFn g_popupBack;
void __fastcall PopupBackHook(uint8_t* page, void*) {  // handler slot 0x44: button B
  if (g_popup) {
    Log("bonus: pop-up cancelled");
    PopupClosed();
  }
  g_popupBack(page);
}

void __cdecl PopupResult(void*, void*, int value) {  // called instead of the engine's delegate thunk
  if (g_keyAnswer >= 0 && GetTickCount() - g_keyTime < 250) value = g_keyAnswer;
  Log("bonus: pop-up answered %d", value);
  PopupClosed();
  g_wait = 0;
  g_choice = value;
}

// The game's own check looks at the loaded world's copy of the flag, and there is one behind the menu; the profile's flag (+0x37e) is
// the one the copy is made from. Either will do.
bool GameCompleted() {
  auto* check = (uint8_t*)Sym("Game_IsCompleted");
  if (!check) return false;
  if (((uint8_t(__cdecl*)())check)()) return true;
  static const uint8_t kFlag[] = {0x8A, 0x80, 0x7E, 0x03, 0x00, 0x00};  // +22: mov eax, [profile]; mov al, [eax+37Eh]
  if (check[0x22] != 0xA1 || memcmp(check + 0x27, kFlag, sizeof kFlag)) return false;
  auto* profile = **(uint8_t***)(check + 0x23);
  return profile && profile[0x37e];
}

bool EpilogueSaveExists();

void ShowPopup() {
  g_canLoad = EpilogueSaveExists();
  bool completed = GameCompleted();
  Log("bonus: pop-up, Epilogue save %d, main game completed %d", g_canLoad, completed);
  struct {
    void* fn;
    uint32_t pad;
    void* self;
    void* call;
  } done = {nullptr, 0, &g_choice, (void*)&PopupResult};
  uint32_t params[16] = {};
  ((void*(__thiscall*)(void*, const Key*, int, const void*, const Key*, int, const Key*, int))Sym("Popup_Ctor"))(
      params, g_canLoad || completed ? &kChoose : &kSpoilers, 0, &done, &kNew, kNewGame, g_canLoad ? &kLoad : &kCancel,
      g_canLoad ? kLoadGame : kNone);
  if (uint8_t* page = g_popupBack ? nullptr : Page(kPopupClass)) {
    void** slot = *(void***)page + 0x44 / 4;
    void* hook = (void*)&PopupBackHook;
    g_popupBack = (PageFn)*slot;
    WriteMem((uintptr_t)slot, &hook, 4);
  }
  g_choice = -1;
  g_popup = true;
  g_xDown = false;
  g_keyAnswer = -1;
  RestoreIcon();
  if (g_canLoad) ShowLoadIcon();
  ((void(__thiscall*)(void*, const void*, int))Sym("Popup_Show"))(*(void**)Sym("g_MenuMgrPtr"), params, 0);
}

void LeavePage(uint8_t* page, uint8_t* menu) {
  PlayFrom(menu, *(uint16_t*)(page + 0xa0) + 1, true);
  SetPlaying(menu, true);
  EndFilmLoop();
  page[0xa2] = 1;
}

uint8_t __fastcall PagePress(uint8_t* model, void*, uint8_t* menu, void* event) {
  if (((uint8_t(__thiscall*)(void*, void*, void*))Sym("MenuModel_Activate"))(model, menu, event)) return 0;
  uint8_t* page = Page(kDlcPageClass);
  if (menu[0x3c] /* opening or closing */ || g_popup || g_choice > 0 || !page || page[0xa2]) return 0;
  if (Pressed(5, event)) {
    ((void(__thiscall*)(void*, void*))Sym("Page_PlaySound"))(page, page + 0x40);
    LeavePage(page, menu);
    return 1;
  }
  if (Pressed(4, event)) {
    ((void(__thiscall*)(void*, void*))Sym("Page_PlaySound"))(page, page + 0x38);
    ShowPopup();
    return 1;
  }
  return 0;
}

// The page's model has a vtable of its own; the handler's slot 0x34 (load) creates the model: `mov [esi], vtable` at +0x1D.
bool PatchPage() {
  static bool done, ok;
  if (done) return ok;
  uint8_t* page = Page(kDlcPageClass);
  if (!page) return false;
  done = true;
  auto* make = (uint8_t*)(*(void***)page)[0x34 / 4];
  if (make[0x1d] != 0xC7 || make[0x1e] != 0x06) {
    Log("bonus: page model NOT found");
    return false;
  }
  auto vt = *(uintptr_t*)(make + 0x1f);
  void* bind = (void*)&PageBind;
  void* press = (void*)&PagePress;
  void *open = (void*)&PageOpen, *close = (void*)&PageClose;
  WriteMem(vt + 0x60, &bind, 4);
  g_pageOpen = *(OpenCloseFn*)(vt + 0x24);
  g_pageClose = *(OpenCloseFn*)(vt + 0x28);
  WriteMem(vt + 0x24, &open, 4);
  WriteMem(vt + 0x28, &close, 4);
  WriteMem(vt + 0x3c, &press, 4);
  return ok = true;
}

// ---- save list ----
typedef HANDLE(WINAPI* FindFirstFn)(LPCWSTR, LPWIN32_FIND_DATAW);
typedef BOOL(WINAPI* FindNextFn)(HANDLE, LPWIN32_FIND_DATAW);
FindFirstFn g_findFirst;
FindNextFn g_findNext;
wchar_t g_dir[MAX_PATH];
HANDLE g_find = INVALID_HANDLE_VALUE;
int g_shown, g_hidden;

// Area code of a save, "<hash>.X05" or "AUTOSAV.X05"; empty if it cannot be read.
void SaveCode(const wchar_t* path, char (&code)[33]) {
  memset(code, 0, sizeof code);
  HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD n = 0;
  SetFilePointer(f, 0x2043, nullptr, FILE_BEGIN);
  if (!ReadFile(f, code, 32, &n, nullptr)) code[0] = 0;
  CloseHandle(f);
}
bool EpilogueCode(const char* code) {
  const char* dot = strchr(code, '.');
  return dot && dot[1] == 'X' && dot[2] == '0' && dot[3] && !dot[4];
}

bool WantSave(const WIN32_FIND_DATAW& d) {
  if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return true;
  wchar_t path[MAX_PATH * 2];
  if (wcslen(g_dir) + wcslen(d.cFileName) >= MAX_PATH * 2) return true;
  wcscpy(path, g_dir);
  wcscat(path, d.cFileName);
  char code[33];
  SaveCode(path, code);
  bool want = EpilogueCode(code) == EpilogueActive();
  (want ? g_shown : g_hidden)++;
  return want;
}

BOOL WINAPI FindNextHook(HANDLE h, LPWIN32_FIND_DATAW d) {
  BOOL r = g_findNext(h, d);
  if (h != g_find) return r;
  while (r && !WantSave(*d)) r = g_findNext(h, d);
  if (!r) {
    DWORD e = GetLastError();
    Log("bonus: save list for the %s: %d saves, %d of the other game left out", EpilogueActive() ? "Epilogue" : "base game", g_shown,
        g_hidden);
    g_find = INVALID_HANDLE_VALUE;
    SetLastError(e);
  }
  return r;
}

HANDLE WINAPI FindFirstHook(LPCWSTR pattern, LPWIN32_FIND_DATAW d) {
  HANDLE h = g_findFirst(pattern, d);
  const wchar_t* star = pattern ? wcsstr(pattern, L"*.PoPSavedGame") : nullptr;
  if (h == INVALID_HANDLE_VALUE || !star || star - pattern >= MAX_PATH) return h;
  wmemcpy(g_dir, pattern, star - pattern);
  g_dir[star - pattern] = 0;
  g_find = h;
  g_shown = g_hidden = 0;
  // The caller looks at this entry before it asks for the next one.
  if (!WantSave(*d) && !FindNextHook(h, d)) d->dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY;  // none left: skipped by the caller
  return h;
}

bool EpilogueSaveExists() {
  wchar_t path[MAX_PATH * 2];
  wcscpy(path, g_dir);
  wcscat(path, L"*.PoPSavedGame");
  WIN32_FIND_DATAW d;
  HANDLE h = g_findFirst(path, &d);
  if (h == INVALID_HANDLE_VALUE) return false;
  bool found = false;
  do {
    char code[33];
    if ((d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || wcslen(g_dir) + wcslen(d.cFileName) >= MAX_PATH * 2) continue;
    wcscpy(path, g_dir);
    wcscat(path, d.cFileName);
    SaveCode(path, code);
    found = EpilogueCode(code);
  } while (!found && g_findNext(h, &d));
  FindClose(h);
  return found;
}

// Picture of a save on the Load page, by area code. The title update shows PreviewGeneric for codes that start with X (0x8265F404).
typedef void*(__thiscall* PictureFn)(uint8_t* model, const char** code);
PictureFn g_picture;

// The picture flashed for one frame while the page opened, in both games, by a fault of the game: a page's animation leaves out what is hidden, and the
// game shows the picture (0x6F07B0) after the animation's step, so it was drawn once without its fade-in. Here it gets that step when it is shown.
void ShowPicture(uint8_t* model) {
  auto* element = *(uint8_t**)(model + 0x7c);
  auto* menu = *(uint8_t**)(model + 0x14);
  if (!element || !menu || (element[0x20] & 1)) return;
  element[0x20] |= 1;
  ((void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t, int))Sym("MenuElement_Advance"))(element, *(uint32_t*)(menu + 0x34), 0,
                                                                                            *(uint16_t*)(menu + 0x10), 1);
}

void* __fastcall PictureHook(uint8_t* model, void*, const char** code) {
  void* spec = g_picture(model, code);
  if (!spec && code && *code && EpilogueCode(*code)) spec = FindMapSpec(*(void**)(model + 0x10), "PreviewGeneric_MapSpec");  // "<hash>.X05"
  if (spec) ShowPicture(model);
  return spec;
}

// Loading screen (TU 826775F8, 8265F710): with the Epilogue selected the title is the content's name and the picture PreviewGeneric, for a new game and
// for a save. PC takes both from the save's area code (0x6E7990, 0x6E80F0), and without one the title and picture of "Into The Storm".
// Page: +0x10 package, +0x54 title, +0x58 picture (its MapSpec at +0x18), +0x149 travelling: the picture is that of the place.
typedef void(__thiscall* LoadingFn)(uint8_t* page);
LoadingFn g_loadingSetup;
void __fastcall LoadingSetupHook(uint8_t* page, void*) {
  g_loadingSetup(page);
  if (!EpilogueActive()) return;
  static const uint32_t kTitle[2] = {0xbaef29d8, 0x7985954b};  // "Into The Storm": loc.cpp answers it with "Epilogue"
  if (void* title = *(void**)(page + 0x54)) (*(void(__thiscall***)(void*, const uint32_t*))title)[0x9c / 4](title, kTitle);
  auto* picture = *(uint8_t**)(page + 0x58);
  void* spec = picture && !page[0x149] ? FindMapSpec(*(void**)(page + 0x10), "PreviewGeneric_MapSpec") : nullptr;
  if (spec) *(void**)(picture + 0x18) = spec;
  Log("loading screen: Epilogue's title, picture %s", spec ? "PreviewGeneric" : "left alone");
}

// The game lists the folder at startup and after changes it makes itself. Runs on the save thread; +0x68 is its state (0 idle).
typedef void(__thiscall* ListFn)(uint8_t* device);
ListFn g_listSaves;
uint8_t* g_device;
void __fastcall ListSavesHook(uint8_t* device, void*) {
  g_device = device;
  g_listSaves(device);
}

// Replacing a save: the game looks its code up in the list (an autosave: "AUTOSAV"), deletes that entry and writes a new file. Both
// take an index in the list (device +4, +8 count, 0x21c bytes each, path at +8; negative: no old file). The list only has the saves
// of the selected game; make sure that no save of the other game is ever deleted, whatever the index.
bool MayDelete(uint8_t* device, int index) {
  if (index < 0 || index >= (int)(*(uint32_t*)(device + 8) & 0x3fff)) return true;  // the game rejects it
  auto* path = (const wchar_t*)(*(uint8_t**)(device + 4) + index * 0x21c + 8);
  char code[33];
  SaveCode(path, code);
  bool ok = !code[0] || EpilogueCode(code) == EpilogueActive();
  const wchar_t* name = wcsrchr(path, L'\\');
  Log("save: old file %ls (%s) %s", name ? name + 1 : path, code, ok ? "deleted" : "KEPT, it belongs to the other game");
  return ok;
}

typedef uint32_t(__thiscall* WriteFn)(uint8_t* device, int index, const wchar_t* title, void*, void*, const char* info, void*, void*,
                                      void*);
WriteFn g_writeSave;
uint32_t __fastcall WriteSaveHook(uint8_t* device, void*, int index, const wchar_t* title, void* c, void* d, const char* info, void* f,
                                  void* g, void* h) {
  Log("save: writing %.32s", info ? info + 4 : "");
  if (!MayDelete(device, index)) index = -2;
  return g_writeSave(device, index, title, c, d, info, f, g, h);
}

typedef uint32_t(__thiscall* DeleteFn)(uint8_t* device, int index);
DeleteFn g_deleteSave;
uint32_t __fastcall DeleteSaveHook(uint8_t* device, void*, int index) { return MayDelete(device, index) ? g_deleteSave(device, index) : 1; }

bool g_listStale;
bool Select(bool epilogue) {
  if (epilogue == EpilogueActive()) return true;
  if (!SelectGame(epilogue)) return false;
  g_listStale = true;
  return true;
}

// After a switch the list still has the other game's saves. The save thread may be busy (it is at start-up): asked every frame, true once
// the list is the right one. No menu may go on before that.
bool ListReady() {
  if (!g_listStale) return true;
  if (!g_device || *(volatile uint32_t*)(g_device + 0x68)) return false;
  g_listStale = false;
  g_listSaves(g_device);
  return true;
}

// ---- front-end states (state: +4 state machine, +0xC PreGameMenuHandler) ----
typedef void(__thiscall* StateFn)(uint8_t* state);
StateFn g_mainEnter, g_mainUpdate, g_mainExit, g_extrasEnter, g_extrasUpdate;

void __fastcall MainEnterHook(uint8_t* state, void*) {
  SetExtrasPage(kExtrasClass);
  RestoreIcon();
  g_mainSkipped = g_pending != kNone;
  if (!g_mainSkipped) return g_mainEnter(state);
  PreGame(state)[0x1cc] = 0;
}

void __fastcall MainExitHook(uint8_t* state, void*) {
  g_shortcutPress = false;
  if (!g_mainSkipped) return g_mainExit(state);
  g_mainSkipped = false;
  g_pending = kNone;
}

// As if the player had chosen the item; its page's film would first play to the end.
void PressItem(uint8_t* page, int item) {
  if (void* host = *(void**)Sym("g_MovieHostPtr"))
    if (void* movies = ((void*(__thiscall*)(void*))Sym("MovieMgr_Get"))(host)) ((void(__thiscall*)(void*))Sym("MovieMgr_StopAll"))(movies);
  *(int32_t*)(page + 0x9c) = item;
  page[0x9a] = 1;
}

void OpenPage(uint8_t* state) {
  SetExtrasPage(kDlcPageClass);
  g_popup = false;
  Log("bonus: opening the page");
  Post(state, kEventExtras);
}

void __fastcall MainUpdateHook(uint8_t* state, void*) {
  uint8_t* pregame = PreGame(state);
  uint8_t* page = ActivePage(pregame);
  if (g_mainSkipped) {
    Choice what = g_pending;
    g_pending = kNone;
    if (!EpilogueActive()) {  // the switch failed
      g_mainSkipped = false;
      return g_mainEnter(state);
    }
    if (what == kBonusPage) return OpenPage(state);
    if (what == kNewGame) {
      ((void(__thiscall*)(void*))Sym("PreGame_NewGame"))(pregame);
      Post(state, kEventLoading);
    } else Post(state, kEventLoadPage);
    return;
  }
  if (g_shortcut && page && page == Page(kMainMenuClass)) {
    if (!EpilogueSaveExists()) {
      Log("bonus: shortcut: no Epilogue save");
      g_shortcut = false;
      return g_mainUpdate(state);
    }
    Select(true);
    if (!SwitchDone(pregame) || !ListReady()) return;
    g_shortcut = false;
    if (!EpilogueActive()) return g_mainUpdate(state);
    Log("bonus: shortcut to the Epilogue's saves");
    PressItem(page, 1);
    g_shortcutPress = true;
  }
  if (!g_shortcutPress && page && page == Page(kMainMenuClass) && page[0x9a] && !*(uint32_t*)(pregame + 0x110) && !pregame[0x1cc]) {
    int item = *(int32_t*)(page + 0x9c);
    if (item == kBonusItem) return OpenPage(state);
    if (item == 0 || item == 1) {
      Select(false);
      if (!SwitchDone(pregame) || !ListReady()) return;
    }
  }
  g_mainUpdate(state);
}

uint32_t& FilmPlaying(uint8_t* pregame) { return *(uint32_t*)(pregame + 0x114); }  // the Load page's film

// The state queues the film of the Extras page, pregame+0xE0. The Bonus content page is drawn on the film of the Load page (+0xCC).
void __fastcall ExtrasEnterHook(uint8_t* state, void*) {
  auto** films = (void**)(PreGame(state) + 0xcc);
  if (*(uint32_t*)g_enterId != kDlcPageClass || !films[0]) return g_extrasEnter(state);
  void* extras = films[5];
  films[5] = films[0];
  g_extrasEnter(state);
  films[5] = extras;
  // Each film has a flag, cleared when it ends.
  FilmPlaying(PreGame(state)) = 1;
  *(uint32_t*)(PreGame(state) + 0x128) = 0;
}

// The playing flag is cleared with the film's last picture, the movie's end mark (+0x2A, set by its update 0x4E8760) follows a picture later, about 30 ms.
// The same film queued in between shows nothing: a black page.
bool FilmClosed(uint8_t* pregame) {
  auto* film = *(uint8_t**)(pregame + 0xcc);
  auto* movie = film ? *(uint8_t**)(film + 4) : nullptr;
  return !movie || movie[0x2a];
}

// Asked every frame once the playing flag is cleared, before a page with the same film opens: let the player close the film, and two frames to forget
// it. Half a second at most.
bool FilmForgotten(uint8_t* pregame) {
  static bool waiting;
  static int closed;
  static DWORD since;
  if (!waiting) {
    waiting = true;
    closed = 0;
    since = GetTickCount();
  }
  if (GetTickCount() - since < 500 && (!FilmClosed(pregame) || ++closed < 3)) return false;
  waiting = false;
  return true;
}

// The Load page's state posts its event here, every frame until the state changes. Its Back always leads to the main menu on PC; in the title update
// (0x8264C548) it leads to the Bonus content page if a DLC is selected.
void __fastcall LoadPagePost(void* machine, void*, int ev) {
  if (ev == kEventMain && EpilogueActive()) {
    uint8_t* pregame = Page(kPreGameClass);
    if (pregame && !FilmForgotten(pregame)) return;  // asked again in the next frame
    Log("bonus: back from the Load page");
    g_pending = kBonusPage;
  }
  ((void(__thiscall*)(void*, int))Sym("StateMachine_PostEvent"))(machine, ev);
}

bool HookLoadPageBack() {
  uintptr_t update = Sym("PreGame_LoadPageUpdate");
  static const uint8_t kPost[] = {0x6A, 0x07, 0x8B, 0x4F, 0x04, 0xE8};  // push 7; mov ecx, [edi+4]; call StateMachine_PostEvent
  if (!update || memcmp((void*)(update + 0x79), kPost, sizeof kPost)) return false;
  return RedirectCall(update + 0x7e, (void*)&LoadPagePost) != 0;
}

void __fastcall ExtrasUpdateHook(uint8_t* state, void*) {
  uint8_t* pregame = PreGame(state);
  uint8_t* page = ActivePage(pregame);
  if (!page || page != Page(kDlcPageClass)) return g_extrasUpdate(state);
  if (pregame[0x1cc]) return Post(state, kEventStartScreen);
  auto* model = *(uint8_t**)(page + 0x74);
  auto* menu = model ? *(uint8_t**)(model + 0x14) : nullptr;
  // The page has no stop of its own at the end of the opening animation (TU 0x826BE6C0).
  if (menu && menu[0x3c] && !page[0xa2] && Frame(menu) >= kHoldFrame) {
    PlayFrom(menu, kHoldFrame, true);
    SetPlaying(menu, false);
  }
  if (g_choice == kNewGame || g_choice == kLoadGame) {
    // Switch to the Epilogue (some 20 ms and a few frames) while the pop-up closes, then close the page. The next page must not queue its film before
    // this one has ended.
    static int frames;  // since the switch was done
    static DWORD start;
    if (!g_wait) {
      Select(true);
      g_wait = 1;
      frames = 0;
    }
    if (!SwitchDone(pregame) || !ListReady()) {
      frames = 0;
      return;
    }
    if (g_wait < 2) {
      if (!frames++) start = GetTickCount();
      if (frames < 30 || GetTickCount() - start < 500) return;  // as long as 30 frames take at 60 fps
      g_wait = 2;
      if (menu) LeavePage(page, menu);
      return;
    }
    if (FilmPlaying(pregame)) return;
    if (g_choice == kLoadGame && !FilmForgotten(pregame)) return;  // the next page plays the same film
    g_pending = (Choice)g_choice;
    g_choice = -1;
    return Post(state, kEventMain);
  }
  if (page[0xa2] && !FilmPlaying(pregame)) Post(state, kEventMain);
}

}  // namespace

void MenuShortcutArm(bool epilogue) {
  static const bool on = ConfigOn("Menu", "EpilogueSaves");
  g_shortcut = on && epilogue;
}

// All skins of the Skin Manager. 0x6CA7E0 answers "is this skin unlocked?" and only that menu asks it. The usual ways are a code (52585854, 13372805),
// finishing the game, or 1001 light seeds for the two prototypes (aa308000, ae5a8004). The TU unlocks only the prototypes, as soon as the Epilogue is
// installed (826659D8, 8265B8B8), and sets their flag in the save; here only the answer is changed, so the saves stay as they are.
void InstallSkins() {
  if (!ConfigOn("Extras", "UnlockSkins")) return;
  static const uint8_t kYes[] = {0xB0, 0x01, 0xC2, 0x04, 0x00};  // mov al, 1; ret 4
  auto* f = (const uint8_t*)Sym("Skin_IsUnlocked");
  if (f[0] != 0x56) {
    Log("bonus: skins: unexpected code");
    return;
  }
  WriteMem((uintptr_t)f, kYes, sizeof kYes);
  Log("bonus: all skins are unlocked (unsealed.ini)");
}

// All five parts of Extras > Art gallery. 0x6D8270 fills the page's list: for each part it reads a flag of the profile, then "test al, al; je locked". Without
// the jump every part is open; the flags stay as they are. The TU has the function unchanged (8265DF80), so this is our own addition.
void InstallArtworks() {
  if (!ConfigOn("Extras", "UnlockArtworks")) return;
  static const uint8_t kCheck[] = {0x84, 0xC0, 0x74, 0x17};  // test al, al; je +17h
  static const uint8_t kNops[] = {0x90, 0x90};
  uintptr_t f = Sym("ArtGallery_Refresh");
  if (!f || memcmp((void*)(f + 0x119), kCheck, sizeof kCheck)) {
    Log("bonus: artworks: unexpected code");
    return;
  }
  WriteMem(f + 0x11B, kNops, sizeof kNops);
  Log("bonus: all artworks are unlocked (unsealed.ini)");
}

void MenuShortcutTick() {
  static int frames;
  if (!g_shortcut || ++frames % 30) return;
  uint8_t* pregame = Page(kPreGameClass);
  uint8_t* page = pregame ? ActivePage(pregame) : nullptr;
  if (!page || page != Page(kStartScreenClass)) return;
  Log("bonus: shortcut: start screen");
  PressItem(page, 0);
}

void InstallBonusMenu() {
  if (!EpilogueInstalled()) {
    Log("bonus: the Epilogue's files are missing, no menu entry");
    return;
  }
  uintptr_t enter = Sym("ExtrasState_Enter"), exit = Sym("ExtrasState_Exit");
  g_enterId = enter + 0x37, g_exitId = exit + 0xe;
  if (!enter || !exit || *(uint32_t*)g_enterId != kExtrasClass || *(uint32_t*)g_exitId != kExtrasClass) {
    Log("bonus: Extras state NOT recognised, no menu entry");
    return;
  }
  static const uint8_t kUpdate[] = {0x53, 0x56, 0x57, 0x8B, 0xF9};  // push ebx; push esi; push edi; mov edi, ecx
  static const uint8_t kExit[] = {0x56, 0x57, 0x8B, 0xF1, 0x8B, 0x0D};
  if (memcmp((void*)Sym("MainState_Exit"), kExit, sizeof kExit)) {
    Log("bonus: main menu state NOT recognised, no menu entry");
    return;
  }
  g_mainEnter = (StateFn)Detour(Sym("MainState_Enter"), (void*)&MainEnterHook, 5, nullptr);
  g_mainUpdate = (StateFn)Detour(Sym("MainState_Update"), (void*)&MainUpdateHook, sizeof kUpdate, kUpdate);
  g_mainExit = (StateFn)Detour(Sym("MainState_Exit"), (void*)&MainExitHook, 10, nullptr);
  g_extrasUpdate = (StateFn)Detour(Sym("ExtrasState_Update"), (void*)&ExtrasUpdateHook, sizeof kUpdate, kUpdate);
  static const uint8_t kEnter[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x0C};
  g_extrasEnter = (StateFn)Detour(enter, (void*)&ExtrasEnterHook, sizeof kEnter, kEnter);
  if (!g_mainEnter || !g_mainUpdate || !g_mainExit || !g_extrasEnter || !g_extrasUpdate) {
    Log("bonus: state hooks FAILED, no menu entry");
    return;
  }
  HookMenuInput();
  if (!HookLoadPageBack()) Log("bonus: Load page NOT recognised, its Back leads to the main menu");
  static const uint8_t kPicture[] = {0x83, 0xEC, 0x3C, 0x83, 0x79, 0x74, 0x00};  // sub esp, 3Ch; cmp dword ptr [ecx+74h], 0
  static const uint8_t kLoading[] = {0x83, 0xEC, 0x08, 0x53,
                                     0x56, 0x57, 0x8B, 0xF1};  // sub esp, 8; push ebx; push esi; push edi; mov esi, ecx
  g_loadingSetup = (LoadingFn)Detour(Sym("LoadingScreen_Setup"), (void*)&LoadingSetupHook, sizeof kLoading, kLoading);
  if (!g_loadingSetup) Log("loading screen: hook FAILED");
  g_picture = (PictureFn)Detour(Sym("LoadPage_Picture"), (void*)&PictureHook, sizeof kPicture, kPicture);
  if (!g_picture) Log("bonus: save pictures NOT hooked");
  static const uint8_t kList[] = {0xB8, 0xBC, 0x26, 0x00, 0x00};  // mov eax, 26BCh (stack size)
  static const uint8_t kDelete[] = {0x57, 0x8B, 0x7C, 0x24, 0x08};
  g_deleteSave = (DeleteFn)Detour(Sym("SaveDevice_Delete"), (void*)&DeleteSaveHook, sizeof kDelete, kDelete);
  static const uint8_t kWrite[] = {0xB8, 0x94, 0x2A, 0x00, 0x00};
  g_writeSave = (WriteFn)Detour(Sym("SaveDevice_Write"), (void*)&WriteSaveHook, sizeof kWrite, kWrite);
  g_listSaves = (ListFn)Detour(Sym("SaveDevice_List"), (void*)&ListSavesHook, sizeof kList, kList);
  g_findNext = (FindNextFn)HookIat("KERNEL32.dll", "FindNextFileW", (void*)&FindNextHook, nullptr);
  g_findFirst = (FindFirstFn)HookIat("KERNEL32.dll", "FindFirstFileW", (void*)&FindFirstHook, nullptr);
  Log("bonus: menu entry %s, save list filter %s", PatchMainMenu() ? "ok" : "FAILED",
      g_listSaves && g_findFirst && g_findNext ? "ok" : "FAILED");
  MenuShortcutArm(true);
}
