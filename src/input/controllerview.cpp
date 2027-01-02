// [Controller] ControllerView = 1: Controls > Xbox 360 Controller shows a picture of the controller with its buttons, as on the consoles, instead of a list.
//
// The PC game still has the picture and its place on the page (element 03AF654A of P_OptionsControls), but hides it (0x59FBF0), and the code that writes
// its ten texts is missing. On the 360 that is 0x8261BBE8 in the main menu and 0x82666730 in the game. The list is on a page of its own that covers
// P_OptionsControls. So when it is opened we hide it, show the picture behind it, and write the texts. The title stays "Controls". Everything else, such as going back,
// stays with the hidden page. Findings: notes/controller.md, "The consoles' controller view".
#include "input/controllerview.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "input/buttons.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <initializer_list>

namespace {

struct Key {
  uint32_t domain, id;
};
struct Page {
  void* vtable;
  void* parent;  // P_OptionsControls
  uint8_t r08[0x14 - 8];
  uint8_t* element;  // the page itself, on its parent
  uint8_t r18[0x48 - 0x18];
  uint8_t keyboard;
};
static_assert(offsetof(Page, element) == 0x14 && offsetof(Page, keyboard) == 0x48);

constexpr uint32_t kPicture = 0x03af654a, kPregame = 0xbaef29d8;  // LocMagmaPregame
const Key kXbox = {kPregame, 0x2060b165};                         // "Xbox 360 Controller"
const struct {
  uint32_t element, text;
} kTexts[] = {
    {0xbceeb389, 0x37dfe97a},  // Block/Gripfall/Drop
    {0x875ae3a7, 0x36e06ad5},  // Talk
    {0x1e53b21d, 0xccbbf1ad},  // Move Prince
    {0xf7301728, 0xb93af375},  // Move camera
    {0x6954828b, 0xb1092990},  // Map
    {0xcbe9831f, 0xeaf54798},  // Menu
    {0xfe865b03, 0xb1915dab},  // Elika
    {0x6e394692, 0x986a8b01},  // Use/Lift Attack
    {0x193e7604, 0x30437b1d},  // Jump
    {0x803727be, 0x246a6aeb},  // Attack
};

typedef void(__thiscall* CloseFn)(Page*, void*);
CloseFn g_close;

uint8_t* Picture(Page* page) {
  return page->parent ? ((uint8_t*(__cdecl*)(void*, uint32_t))Sym("Menu_FindWidget"))(page->parent, kPicture) : nullptr;
}

void SetVisible(uint8_t* element, bool on) { element[0x20] = (uint8_t)((element[0x20] & ~1) | (on ? 1 : 0)); }

void __fastcall CloseHook(Page* page, void*, void* arg) {
  uint8_t* picture = page->keyboard ? nullptr : Picture(page);
  if (picture) SetVisible(picture, false);
  g_close(page, arg);
}

// ---- the places of the labels on the PS3, for the picture of its controller

// What the PS3's layout (area DB70192E of MagmaCommon_MGB) adds to the 360's, which the PC has too: x, y in English, x, y in the other languages
const struct {
  uint32_t element;
  int8_t x, y, x2, y2;
} kPs3Places[] = {{0x03af654a, -1, 0, 0, 0},     {0xbceeb389, 4, 0, 0, 0},    {0x875ae3a7, -1, 0, 0, 0},    {0x1e53b21d, 2, 9, 3, 9},
                  {0x6954828b, 11, -10, 9, -10}, {0xf7301728, 0, -5, 13, -6}, {0xcbe9831f, -2, 11, -1, 11}, {0x803727be, -26, 3, -26, 2},
                  {0x193e7604, -10, 3, -10, 5},  {0x6e394692, 1, 0, 1, 5},    {0xfe865b03, 0, 0, 0, 6}};
const uint8_t kArea[] = {0x14, 0x2E, 0x19, 0x70, 0xDB, 0, 0, 0, 0, 0x0A};  // in this order: the picture, then the texts
constexpr uint32_t kAreaSize = 0x700, kPlace = 45;                         // from an element's crc to its left, right, top, bottom (i16)
constexpr int16_t kEnglishTop = 395;                                       // of the first text, 393 in the other languages

// See gametitle.cpp
struct Entry {
  uint32_t language, platform;
  uint8_t* data;
  uint32_t count, capacity;
  uint8_t rest[0x18];
};
static_assert(sizeof(Entry) == 0x2C);

uint8_t* Find(uint8_t* from, uint8_t* end, const void* what, size_t n) {
  for (; from + n <= end; from++)
    if (!memcmp(from, what, n)) return from;
  return nullptr;
}

bool MoveLabels(uint8_t* data, uint32_t count) {
  uint8_t* area = Find(data, data + count, kArea, sizeof kArea);
  if (!area || area + kAreaSize > data + count) return false;
  uint8_t* places[_countof(kPs3Places)];
  for (size_t i = 0; i < _countof(kPs3Places); i++) {
    places[i] = Find(area, area + kAreaSize - kPlace - 8, &kPs3Places[i].element, 4);
    if (!places[i]) return false;
    places[i] += kPlace;
  }
  int16_t top;
  memcpy(&top, places[1] + 4, 2);
  const bool english = top == kEnglishTop;
  for (size_t i = 0; i < _countof(kPs3Places); i++) {
    auto& p = kPs3Places[i];
    int16_t v[4];
    memcpy(v, places[i], sizeof v);
    v[0] += english ? p.x : p.x2, v[1] += english ? p.x : p.x2;
    v[2] += english ? p.y : p.y2, v[3] += english ? p.y : p.y2;
    memcpy(places[i], v, sizeof v);
  }
  return true;
}

// ---- the place of the picture on the page

// The consoles have the options above the picture, on the same page. We hide them, so the picture is moved up, about to the middle between the title and the
// bottom. MagmaPregame_MGB and MagmaInGame_MGB have the element several times, in layouts 960 and 720 units high, and only we show it: all are moved.
// The element has a position for each step of the page's animations: crc, 11 bytes, number of steps (u32), then 42 bytes per step.
constexpr int16_t kUp = 60;
struct Place {  // at +0x16 of a step
  int16_t w, h, x, y;
  float scaleX, scaleY;
};
static_assert(sizeof(Place) == 16);
bool MoveUp(uint8_t* data, uint32_t size) {
  constexpr uint32_t kCount = 0xF, kSteps = 0x13, kStep = 42, kPlaceInStep = 0x16;
  uint8_t* end = data + size;
  bool done = false;
  for (uint8_t* p = data; (p = Find(p, end, &kPicture, 4)) && p + kSteps <= end; p += 4) {
    uint32_t n;
    memcpy(&n, p + kCount, 4);
    if (!n || n > 16 || p + kSteps + n * kStep > end) continue;
    Place places[16];
    bool ok = true;
    for (uint32_t i = 0; i < n; i++) {
      Place& q = places[i];
      memcpy(&q, p + kSteps + i * kStep + kPlaceInStep, sizeof q);
      ok &= q.w == 640 && q.h == 360 && q.x == 0 && q.scaleX == 1 && q.scaleY == 1;
      q.y -= kUp;
    }
    for (uint32_t i = 0; ok && i < n; i++) memcpy(p + kSteps + i * kStep + kPlaceInStep, &places[i], sizeof(Place));
    done |= ok;
  }
  return done;
}

typedef void(__thiscall* SerializeFn)(uint8_t* self, void* serializer);
SerializeFn g_serialize;
void __fastcall SerializeHook(uint8_t* self, void*, void* serializer) {
  g_serialize(self, serializer);
  const bool playstation = PackController() == ControllerPicture::kPlayStation;
  Entry* e = *(Entry**)(self + 8);
  uint32_t n = *(uint32_t*)(self + 0xC) & 0x3FFF, done = 0, up = 0;
  for (uint32_t i = 0; e && i < n; i++) {
    if (!e[i].data) continue;
    up += MoveUp(e[i].data, e[i].count);
    done += playstation && MoveLabels(e[i].data, e[i].count);
  }
  if (up) Log("controller view: picture moved up in %u of %u layouts", up, n);
  if (done) Log("controller view: labels moved for the PS3's controller in %u of %u layouts", done, n);
}

// ---- "Xbox 360 Controller", the menu item

// Only the name is replaced, so the rest stays as it is in any language, also in translations by fans. "Xbox 360", with (R) or TM after either word.
bool ReplaceName(const wchar_t* in, size_t len, wchar_t* out, size_t size) {
  static const wchar_t kName[] = L"PlayStation";
  auto mark = [&](size_t i) { return i < len && (in[i] == 0xAE || in[i] == 0x2122) ? i + 1 : i; };
  for (size_t i = 0; i + 4 <= len; i++) {
    if (_wcsnicmp(in + i, L"Xbox", 4)) continue;
    size_t end = mark(i + 4);
    while (end < len && (in[end] == L' ' || in[end] == 0xA0)) end++;
    if (end + 3 > len || wcsncmp(in + end, L"360", 3)) continue;
    end = mark(end + 3);
    if (i + _countof(kName) + len - end > size) return false;
    swprintf_s(out, size, L"%.*s%s%.*s", (int)i, in, kName, (int)(len - end), in + end);
    return true;
  }
  return false;
}

// An entry of the game's text map: a std::wstring at +8 (text or pointer to it at +0xC, length, capacity), the id at +0x24
struct TextEntry {
  uint8_t r00[0xC];
  union {
    wchar_t text[8];
    const wchar_t* ptr;
  };
  uint32_t length, capacity;
  uint8_t rest[0x40 - 0x24];
};
static_assert(offsetof(TextEntry, length) == 0x1C);

typedef void*(__thiscall* NameFindFn)(void* self, const uint32_t* key);
NameFindFn g_nameFind;
void* __fastcall NameFindHook(void* self, void*, const uint32_t* key) { return ControllerMenuText(key, g_nameFind(self, key)); }

}  // namespace

void* ControllerMenuText(const uint32_t* key, void* found) {
  if (!found || key[0] != kXbox.domain || key[1] != kXbox.id || !g_close || PackController() != ControllerPicture::kPlayStation)
    return found;
  // The pages keep the pointer, so there is one entry for good: the language does not change while the game runs.
  static TextEntry entry;
  static wchar_t text[128];
  static const bool replaced = [&] {
    memcpy(&entry, found, sizeof entry);
    bool ok = ReplaceName(entry.capacity < 8 ? entry.text : entry.ptr, entry.length, text, _countof(text));
    Log(ok ? "controller view: the menu item is \"%ls\" now" : "controller view: no \"Xbox 360\" in the menu item, it stays", text);
    entry.ptr = text, entry.length = (uint32_t)wcslen(text), entry.capacity = _countof(text) - 1;
    return ok;
  }();
  return replaced ? &entry : found;
}

void ShowControllerView(void* p) {
  auto* page = (Page*)p;
  if (!g_close || page->keyboard || !page->element) return;
  uint8_t* picture = Picture(page);
  void* content = picture ? *(void**)(picture + 0xC) : nullptr;
  void* area = content ? ((void*(__thiscall*)(void*, void*))(*(void***)content)[2])(content, *(void**)Sym("g_MagmaAreaType")) : nullptr;
  if (!area) {
    Log("controller view: NO picture on the page (%p, %p), the list stays", picture, content);
    return;
  }
  for (auto& t : kTexts) {
    static Key key;
    key = {kPregame, t.text};
    ((void(__thiscall*)(void*, uint32_t, const Key*))Sym("MagmaArea_SetText"))(area, t.element, &key);
  }
  SetVisible(page->element, false);
  SetVisible(picture, true);
  Log("controller view: shown");
}

void InstallControllerView() {
  if (!ConfigOn("Controller", "ControllerView")) return;
  // push esi; mov esi, ecx; cmp dword ptr [esi + 0x20], 0
  static const uint8_t kProlog[] = {0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x20, 0x00};
  uintptr_t close = Sym("ControlsPage_Close");
  for (const char* s : {"MagmaArea_SetText", "g_MagmaAreaType", "Menu_FindWidget"})
    if (!Sym(s)) close = 0;
  if (close) g_close = (CloseFn)Detour(close, (void*)&CloseHook, sizeof kProlog, kProlog);
  uintptr_t vtable = Sym("MagmaMgbFile_Vtbl");
  if (g_close && vtable) {
    auto* slot = (uintptr_t*)vtable + 2;  // Serialize, or the hook of gametitle.cpp
    g_serialize = (SerializeFn)*slot;
    void* hook = (void*)&SerializeHook;
    WriteMem((uintptr_t)slot, &hook, sizeof hook);
  }
  // push ebx; push ebp; push esi; mov esi, [ecx + 8]. With the Epilogue installed loc.cpp has hooked it already and calls ControllerMenuText.
  static const uint8_t kFind[] = {0x53, 0x55, 0x56, 0x8B, 0x71, 0x08};
  uintptr_t find = Sym("NameMapFind");
  if (g_close && find && !memcmp((void*)find, kFind, sizeof kFind))
    g_nameFind = (NameFindFn)Detour(find, (void*)&NameFindHook, sizeof kFind, kFind);
  Log(g_close ? "controller view: ok" : "controller view: FAILED, the list stays");
}
