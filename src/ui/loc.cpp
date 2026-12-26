// Localization diagnostics / DLC string fallback (see notes/pc_engine_map.md section 7).
#include "ui/loc.h"
#include "ui/hints.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "dlc/forgeread.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <string>
#include <vector>

namespace {

uint32_t g_seen[4096];
int g_nSeen;
bool Seen(uint32_t k) {  // true the first time k is passed
  for (int i = 0; i < g_nSeen; i++)
    if (g_seen[i] == k) return false;
  if (g_nSeen < 4096) g_seen[g_nSeen++] = k;
  return true;
}

// ---- DLC data tables --------------------------------------------------------------------------------------
// On the 360 the title update merges two tables from the Epilogue world into the game when the DLC world is
// loaded: DLCLocalizationAddon registers the DLC LocalizationPackages with the LocalizationManager (their strings
// have their own id range, 100000+), and DLCExtraOasisInfoAddon adds the dialogue sound -> subtitle string id
// entries to the ExtraOasisInfoManager. Both addons are opaque blobs here and the DLC world never loads them
// (they are only referenced from the DLCWorldComponent blob), so neither table reached the PC engine: every DLC
// dialogue had no subtitle entry. We read both tables straight from the converted forges and answer the engine's
// lookups ourselves whenever the base tables miss.
struct DlcString {
  uint32_t id;
  std::wstring text;
};
struct DlcOasis {
  uint32_t str, sound, kind;
  uint8_t flag;
};
std::vector<DlcString> g_dlcStr;
std::vector<DlcOasis> g_dlcOasis;
uint32_t g_dlcLang = 0xFFFFFFFF;     // language enum of the loaded DLC package
char g_dlcLangName[32] = "English";  // its name ("LocalizationPackage_<name>")
CRITICAL_SECTION g_dlcCs;
volatile LONG g_dlcState;  // 0 = not tried, 1 = loading, 2 = done

constexpr uint32_t kLocStringClass = 0x5fc9ce4d;       // LocalizedString
constexpr uint32_t kExtraOasisInfoClass = 0x50ed52f8;  // ExtraOasisInfo
constexpr uint32_t kDlcOasisObj = 0xe5298007;          // DLCExtraOasisInfoAddon object in the DLCWorld entry
const char kLodForge[] = "DataPC_lod_dlc.forge";
const char kWorldForge[] = "DataPC_DLCWorld.forge";

uint32_t U32(const uint8_t* p) {
  uint32_t v;
  memcpy(&v, p, 4);
  return v;
}

// LocalizationPackage body: class id, language, count, then per string
//   {u8 0, u32 objId, u32 classId(LocalizedString), u32 id, u32 chars, wchar text[chars], 7 bytes}
// (the 5 bytes before each class id are the inline-object header). Returns false when it does not parse.
bool ParsePackage(const std::vector<uint8_t>& b, uint32_t* lang, std::vector<DlcString>* out) {
  size_t i = 0;
  for (; i + 4 <= b.size(); i++)
    if (U32(&b[i]) == kLocStringClass) break;
  if (i < 13 || i + 4 > b.size()) return false;
  *lang = U32(&b[i - 13]);
  uint32_t count = U32(&b[i - 9]);
  size_t pos = i;
  while (pos + 12 <= b.size() && U32(&b[pos]) == kLocStringClass) {
    uint32_t id = U32(&b[pos + 4]), n = U32(&b[pos + 8]);
    if (n > 0x10000 || pos + 12 + 2ull * n > b.size()) return false;
    out->push_back({id, std::wstring((const wchar_t*)&b[pos + 12], n)});
    pos += 12 + 2ull * n + 7;
  }
  return out->size() == count;
}

// DLCExtraOasisInfoAddon body: class id, ..., u32 count, then per entry
//   {u8 0, u32 objId, u32 classId(ExtraOasisInfo), u32 stringId, u32 soundId, u32 kind, u8 flag}  (22 bytes).
bool ParseOasis(const std::vector<uint8_t>& b, std::vector<DlcOasis>* out) {
  size_t i = 0;
  for (; i + 4 <= b.size(); i++)
    if (U32(&b[i]) == kExtraOasisInfoClass) break;
  if (i < 9 || i + 4 > b.size()) return false;
  uint32_t count = U32(&b[i - 9]);
  for (size_t pos = i; pos + 17 <= b.size() && U32(&b[pos]) == kExtraOasisInfoClass; pos += 22)
    out->push_back({U32(&b[pos + 4]), U32(&b[pos + 8]), U32(&b[pos + 12]), b[pos + 16]});
  return out->size() == count;
}

// Language enum of the package the LocalizationManager currently uses (0xFFFFFFFF = not loaded yet).
uint32_t MainLanguage() {
  uint8_t* mgr = *(uint8_t**)Sym("g_LocMgr");
  if (!mgr) return 0xFFFFFFFF;
  uint32_t* h = *(uint32_t**)(mgr + 0x10);
  if (!h || !(h[2] & 0x10000000) || !h[0]) return 0xFFFFFFFF;
  return *(uint32_t*)(h[0] + 8);
}

void LoadDlcTables() {
  if (GetFileAttributesA(kLodForge) == INVALID_FILE_ATTRIBUTES) {
    Log("loc: no %s, DLC string tables off", kLodForge);
    return;
  }
  uint32_t lang = MainLanguage();
  // The DLC has no package for some languages (Polish, Chinese, Hungarian, Russian): use English there.
  std::vector<DlcString> eng, match;
  uint32_t engLang = 0xFFFFFFFF;
  for (const auto& e : ForgeObjects::List(kLodForge, "LocalizationPackage_")) {
    auto body = ForgeObjects::Read(kLodForge, e.name, 0, e.id);
    std::vector<DlcString> v;
    uint32_t l = 0;
    if (!ParsePackage(body, &l, &v)) {
      Log("loc: %s does not parse (%u bytes)", e.name, (unsigned)body.size());
      continue;
    }
    if (!strcmp(e.name, "LocalizationPackage_English")) {
      eng = v;
      engLang = l;
    }
    if (l == lang) {
      match = v;
      strncpy(g_dlcLangName, e.name + 20, sizeof g_dlcLangName - 1);
    }
  }
  if (match.empty() && !eng.empty()) {
    match = eng;
    lang = engLang;
    strcpy(g_dlcLangName, "English");
  }
  std::stable_sort(match.begin(), match.end(), [](const DlcString& a, const DlcString& b) { return a.id < b.id; });
  g_dlcStr = std::move(match);
  g_dlcLang = lang;

  if (GetFileAttributesA(kWorldForge) != INVALID_FILE_ATTRIBUTES) {
    auto body = ForgeObjects::Read(kWorldForge, "DLCWorld", 0, kDlcOasisObj);
    std::vector<DlcOasis> v;
    if (ParseOasis(body, &v)) g_dlcOasis = std::move(v);
    else Log("loc: DLCExtraOasisInfoAddon does not parse (%u bytes)", (unsigned)body.size());
    std::stable_sort(g_dlcOasis.begin(), g_dlcOasis.end(), [](const DlcOasis& a, const DlcOasis& b) { return a.sound < b.sound; });
  }
  Log("loc: DLC tables: %u strings (language %u, game language %u), %u dialogue entries", (unsigned)g_dlcStr.size(), g_dlcLang,
      MainLanguage(), (unsigned)g_dlcOasis.size());
}

// Loads once, on the first lookup that misses in the base tables. Safe to call from any thread.
bool DlcReady() {
  if (g_dlcState == 2) return true;
  EnterCriticalSection(&g_dlcCs);
  if (g_dlcState == 0) {
    g_dlcState = 1;
    if (MainLanguage() == 0xFFFFFFFF) {  // the base package is not loaded yet: try again at the next miss
      g_dlcState = 0;
      LeaveCriticalSection(&g_dlcCs);
      return false;
    }
    LoadDlcTables();
    g_dlcState = 2;
  }
  LeaveCriticalSection(&g_dlcCs);
  return g_dlcState == 2;
}

const DlcString* FindDlcString(uint32_t id) {
  auto it = std::lower_bound(g_dlcStr.begin(), g_dlcStr.end(), id, [](const DlcString& s, uint32_t v) { return s.id < v; });
  return it != g_dlcStr.end() && it->id == id ? &*it : nullptr;
}

const DlcOasis* FindDlcOasis(uint32_t sound) {
  auto it = std::lower_bound(g_dlcOasis.begin(), g_dlcOasis.end(), sound, [](const DlcOasis& s, uint32_t v) { return s.sound < v; });
  return it != g_dlcOasis.end() && it->sound == sound ? &*it : nullptr;
}

// ---- Save / area names ------------------------------------------------------------------------------------
// The save file name and the map/loading screens show the area's display name: NameMapFind({0xbd56f760,
// crc32(UPPER(area code))}) returns an entry of the UI string table (MagmaMgbFile objects, one {crc, text} pair per
// string). The area code comes from a switch over the world's area ids; the Epilogue's areas are the codes X01..X0B
// (X00 = unmapped). The title update adds those names to its own copy of the UI table; the converted Epilogue forges
// carry none, so the lookup missed and the game used its "NAME_ERROR" placeholder (saves were named NAME_ERROR). We
// answer those keys with a clone of an existing entry whose text is the localized word for "Epilogue".
constexpr uint32_t kNameDomain = 0xbd56f760;
uint32_t g_epilogueKeys[12];  // crc32("X00") .. crc32("X0B")

uint32_t Crc32Upper(const char* s) {
  uint32_t c = 0xFFFFFFFFu;
  for (; *s; s++) {
    c ^= (uint8_t)toupper((uint8_t)*s);
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return ~c;
}

typedef void*(__thiscall* NameFindFn)(void* self, const uint32_t* key);
NameFindFn g_nameFind;
int g_nameLogged;

// Entry layout (class derived from the vtable at 0xD3A1C8): +0 vtable, +8 std::wstring (+0xC buffer or pointer,
// +0x1C size, +0x20 capacity), +0x24 hash. Answers are clones of a live entry; a small ring keeps several alive.
struct FakeSlot {
  uint8_t e[0x40];
  wchar_t text[256];
};
FakeSlot g_fake[64];
int g_fakeNext;
uint8_t g_fakeTemplate[0x40];
bool g_fakeReady;

const wchar_t* EpilogueWord() {
  const char* name = g_dlcLangName;
  if (!strcmp(name, "French")) return L"\u00C9pilogue";
  if (!strcmp(name, "German") || !strcmp(name, "Czech")) return L"Epilog";
  if (!strcmp(name, "Italian")) return L"Epilogo";
  if (!strcmp(name, "Spanish")) return L"Ep\u00EDlogo";
  if (!strcmp(name, "Dutch")) return L"Epiloog";
  return L"Epilogue";
}

// Area id (+0x14C) -> area code (std "TL"-like short code) of the current position; used for the names of saves. The PC
// code only knows the base game's areas and falls back to the code of the world ("X00" for the Epilogue). The title
// update (0x82659E58) adds this table.
typedef void(__thiscall* AreaCodeFn)(void* self, char** out);
typedef void(__thiscall* AStrAssignFn)(char** slot, const char* s);
AreaCodeFn g_areaCode;
void __fastcall AreaCodeHook(uint8_t* self, void*, char** out) {
  static const uint32_t kAreas[11] = {0x60ae0015, 0x60ae0021, 0x60ae0026, 0x60ae002b, 0x60ae0030, 0x60ae0035,
                                      0x60ae003a, 0x60ae003f, 0x60ae0044, 0x60ae0049, 0x60ae004e};
  uint32_t area = *(uint32_t*)(self + 0x14c);
  static uint32_t last = 1;
  if (area != last) {
    last = area;
    Log("area: id %08x, world %08x", area, *(uint32_t*)(self + 0x150));
  }
  for (int i = 0; i < 11; i++)
    if (kAreas[i] == area) {
      char code[8];
      sprintf(code, "X%02X", i + 1);
      ((AStrAssignFn)Sym("AString_Assign"))(out, code);
      return;
    }
  g_areaCode(self, out);
}

void* FakeEntry(void* self, uint32_t hash, const wchar_t* text) {
  if (!g_fakeReady) {
    uint32_t k[2] = {kNameDomain, 0x138e3c0c};  // "Pause menu": a live entry to clone (vtable and layout)
    void* real = g_nameFind(self, k);
    if (!real) return nullptr;
    memcpy(g_fakeTemplate, real, sizeof g_fakeTemplate);
    g_fakeReady = true;
  }
  for (FakeSlot& f : g_fake)  // widgets keep the pointer, so the same question gets the same answer
    if (*(uint32_t*)(f.e + 0x24) == hash && !wcsncmp(f.text, text, 255)) return f.e;
  FakeSlot& f = g_fake[g_fakeNext++ & 63];
  memcpy(f.e, g_fakeTemplate, sizeof f.e);
  wcsncpy(f.text, text, 255);
  f.text[255] = 0;
  *(const wchar_t**)(f.e + 0xC) = f.text;
  *(uint32_t*)(f.e + 0x1C) = (uint32_t)wcslen(f.text);
  *(uint32_t*)(f.e + 0x20) = 255;
  *(uint32_t*)(f.e + 0x24) = hash;
  return f.e;
}

constexpr uint32_t kPregameDomain = 0xbaef29d8;   // LocMagmaPregame: here only the Bonus content menu
constexpr uint32_t kTutorialDomain = 0x9f36e49d;  // LocMagmaTutorials: tutorial text by name

constexpr uint32_t kIntoTheStorm = 0x7985954b;  // "Into The Storm", the loading screen's title for a new game

void* __fastcall NameFindHook(void* self, void*, const uint32_t* key) {
  void* r = g_nameFind(self, key);
  if (r && key[0] == kPregameDomain && key[1] == kIntoTheStorm && EpilogueActive()) {
    DlcReady();  // picks the language
    void* e = FakeEntry(self, key[1], EpilogueWord());
    return e ? e : r;
  }
  if (r || (key[0] != kNameDomain && key[0] != kTutorialDomain && key[0] != kPregameDomain)) return r;
  bool epilogueArea = false;
  if (key[0] == kNameDomain)
    for (uint32_t h : g_epilogueKeys) epilogueArea |= h == key[1];
  DlcReady();  // picks the language of the DLC strings
  const wchar_t* text = DlcUiText(key[0], key[1], LocDlcLanguage());
  if (!text && (epilogueArea || (key[0] == kPregameDomain && key[1] == kTextEpilogue))) text = EpilogueWord();  // X00 (unmapped area)
  if (text) {
    r = FakeEntry(self, key[1], text);
    if (g_nameLogged < 40 && Seen(key[1] + 1)) {
      g_nameLogged++;
      Log("namemap: DLC key %08x %08x -> '%ls'", key[0], key[1], r ? text : L"(no clone source)");
    }
    return r;
  }
  if (key[0] == kNameDomain && g_nameLogged < 60 && Seen(key[1] ^ 0x5555)) {
    g_nameLogged++;
    Log("namemap: miss key %08x %08x", key[0], key[1]);
  }
  return r;
}

typedef void(__thiscall* GetStringFn)(void* mgr, uint32_t id, void* out);
GetStringFn g_getString;
typedef int(__stdcall* FindIndexFn)(void* pkg, uint32_t id);
typedef void(__thiscall* AssignWFn)(void* str, const wchar_t* s);
int g_strLogged;

// LocalizationManager::GetString(id, std::wstring* out). The base table first; when it has no such id, the DLC
// package of the same language (the 360 merges it into the manager's package).
void __fastcall GetStringHook(void* mgr, void*, uint32_t id, void* out) {
  g_getString(mgr, id, out);
  uint32_t* h = *(uint32_t**)((uint8_t*)mgr + 0x10);
  bool inBase = false;
  if (h && (h[2] & 0x10000000) && h[0] && id != 0xFFFFFFFF) inBase = ((FindIndexFn)Sym("LocPkg_FindIndex"))((void*)h[0], id) != -1;
  const DlcString* d = nullptr;
  // `out` is the engine's string slot: a single wchar_t* (nullptr or an allocation), assigned by WString_Assign.
  if (!inBase && id != 0xFFFFFFFF && DlcReady() && (d = FindDlcString(id))) {
    if (g_strLogged < 3)
      Log("locstr: assigning id %u out=%p *out=%p text=%p len=%u", id, out, *(void**)out, d->text.c_str(), (unsigned)d->text.size());
    ((AssignWFn)Sym("WString_Assign"))(out, d->text.c_str());
  }
  if (g_strLogged < 600 && Seen(id * 31 + 7)) {
    g_strLogged++;
    const wchar_t* w = *(const wchar_t**)out;
    char buf[80] = "";
    if (w) WideCharToMultiByte(CP_UTF8, 0, w, -1, buf, sizeof buf - 1, nullptr, nullptr);
    Log("locstr: id %u (%s) -> '%s'", id, inBase ? "base" : d ? "DLC" : "missing", buf);
  }
}

// ExtraOasisInfoManager::Find(soundId, &stringId, &flag, &kind): dialogue sound -> subtitle string id. Defaults on a
// miss are stringId -1, flag 0, kind 6.
typedef void(__thiscall* OasisFindFn)(void* self, uint32_t sound, uint32_t* strId, uint8_t* flag, uint32_t* kind);
OasisFindFn g_oasis;
int g_oasisLogged;
void __fastcall OasisHook(void* self, void*, uint32_t sound, uint32_t* strId, uint8_t* flag, uint32_t* kind) {
  g_oasis(self, sound, strId, flag, kind);
  bool dlc = false;
  if (*strId == 0xFFFFFFFF && EpilogueActive() && DlcReady())
    if (const DlcOasis* e = FindDlcOasis(sound)) {
      *strId = e->str;
      *kind = e->kind;
      *flag = e->flag;
      dlc = true;
    }
  if (g_oasisLogged < 400 && Seen(sound * 13 + 5)) {
    g_oasisLogged++;
    Log("oasis: sound %08x -> string %d kind %u flag %u%s", sound, (int)*strId, *kind, *flag, dlc ? " (DLC)" : "");
  }
}

}  // namespace

uint32_t LocDlcLanguage() { return g_dlcLang == 0xFFFFFFFF ? 1 : g_dlcLang; }

void LocObjectCreated(unsigned classId, unsigned objId, void* obj) {
  static int n;
  if (n++ < 150)
    Log("loc: created class %08x (%s) obj %08x at %p", classId, FindClass(classId) ? FindClass(classId)->name : "?", objId, obj);
}

// UNSEALED_LOC_SELFTEST=<seconds>: after that delay, once in the DLC world, calls the three lookups the way the game
// does and logs the results (for tools/pctest.py runs, where nobody saves a game or reads subtitles).
DWORD WINAPI SelfTest(void* arg) {
  Sleep((DWORD)(uintptr_t)arg * 1000);
  for (int i : {1, 5, 11, 0}) {
    char code[8];
    sprintf(code, "X%02X", i);
    uint32_t key[2] = {kNameDomain, Crc32Upper(code)};
    void* e = NameFindHook(*(void**)Sym("g_NameMap"), nullptr, key);
    uint8_t* o = (uint8_t*)e;
    const wchar_t* w = !o ? L"(null)" : *(uint32_t*)(o + 0x20) >= 8 ? *(const wchar_t**)(o + 0xC) : (const wchar_t*)(o + 0xC);
    Log("selftest: area %s key %08x -> %p '%ls'", code, key[1], e, w);
  }
  for (const char* nm : {"DLC_TUT_SPRINT", "DLC_TUT_SPRINT_EXIT", "DLC_TUT_MK_WEAK", "DLC_TUT_MK_WEAK_EXIT", "DLCCollectedFrescoText",
                         "TUT_FIGHT_ELIKA_KO_EXIT"}) {
    uint32_t key[2] = {kTutorialDomain, Crc32Upper(nm)};
    void* e = NameFindHook(*(void**)Sym("g_NameMap"), nullptr, key);
    uint8_t* o = (uint8_t*)e;
    const wchar_t* w = !o ? L"(null)" : *(uint32_t*)(o + 0x20) >= 8 ? *(const wchar_t**)(o + 0xC) : (const wchar_t*)(o + 0xC);
    Log("selftest: tutorial %s -> %p '%ls'", nm, e, w);
  }
  {
    char* code = nullptr;  // leaked, test only
    ((void(__stdcall*)(char**))Sym("CurrentAreaCode"))(&code);
    Log("selftest: current area code '%s'", code ? code : "(null)");
  }
  for (uint32_t id : {100179u, 101453u, 25u, 99999999u}) {
    wchar_t* slot = nullptr;
    GetStringHook(*(void**)Sym("g_LocMgr"), nullptr, id, &slot);
    Log("selftest: string %u -> '%ls'", id, slot ? slot : L"(null)");
  }
  for (uint32_t snd : {0x47e0a4u, 0x47e0a2u, 0x436c8au}) {
    uint32_t str = 0xFFFFFFFF, kind = 6;
    uint8_t flag = 0;
    OasisHook(*(void**)Sym("g_OasisMgr"), nullptr, snd, &str, &flag, &kind);
    Log("selftest: sound %08x -> string %d kind %u flag %u", snd, (int)str, kind, flag);
  }
  return 0;
}

void InstallLocHooks() {
  if (const char* t = getenv("UNSEALED_LOC_SELFTEST")) CreateThread(nullptr, 0, SelfTest, (void*)(uintptr_t)atoi(t), 0, nullptr);
  g_nameFind = (NameFindFn)Detour(Sym("NameMapFind"), (void*)&NameFindHook, 6, nullptr);
  g_getString = (GetStringFn)Detour(Sym("LocMgr_GetString"), (void*)&GetStringHook, 11, nullptr);
  g_oasis = (OasisFindFn)Detour(Sym("OasisMgr_Find"), (void*)&OasisHook, 5, nullptr);
  g_areaCode = (AreaCodeFn)Detour(Sym("GameMgr_AreaCode"), (void*)&AreaCodeHook, 9, nullptr);
  if (!g_areaCode) Log("loc: area code hook FAILED");
  InitializeCriticalSection(&g_dlcCs);
  for (int i = 0; i < 12; i++) {
    char code[8];
    sprintf(code, "X%02X", i);
    g_epilogueKeys[i] = Crc32Upper(code);
  }
  Log("loc: hooks namemap %s, getstring %s, oasis %s", g_nameFind ? "ok" : "FAILED", g_getString ? "ok" : "FAILED",
      g_oasis ? "ok" : "FAILED");
}
