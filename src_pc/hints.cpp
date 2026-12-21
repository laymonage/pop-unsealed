// Tutorial hints of the Epilogue.
//
// Two things were missing on PC (see notes/epilogue_hints.md):
//  1. The text. The DLC hints are named DLC_TUT_SPRINT / _EXIT and DLC_TUT_MK_WEAK / _EXIT. Their texts are not in the
//     tutorial table of the game (LocMagmaTutorials); the title update keeps them in its own LocStringId table, built
//     in code (0x824466C8, extracted by tools/gen_dlc_strings.py into dlcstrings.inc). The tutorial label asks
//     NameMapFind({0x9f36e49d, crc32(name)}); loc.cpp answers misses through DlcUiText below.
//  2. The rule. DLCGraphAddon (0xe2fd8089) adds the rulebook 0xe2fd808a (GenericRule "DLC_Sprint_Rule" with a
//     TutorialExecution) to the TutorialGraph 0x14a38039 of the base game when the DLC world loads (TU
//     DLCGraphAddon vtable +0x38 = 0x821B0000: Graph::AddRuleBook 0x82444730). The addon is an opaque object on PC, so
//     nothing added the rulebook. HintsTick adds it once both objects exist.
#include "hints.h"
#include "classes.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <initializer_list>

namespace {

struct UiString { int lang, idx; const wchar_t* text; };
const UiString kStrings[] = {
#include "dlcstrings.inc"
};

// LocStringId index -> enum name (crc32 of the exact name is the NameMap key). 5 = DLCCollectedFrescoText, 9..12 hints,
// 13..23 area names in the order of the area codes X01..X0B (TU 0x82659E58).
const char* const kNames[24] = {nullptr, nullptr, nullptr, nullptr, nullptr, "DLCCollectedFrescoText", nullptr, nullptr, nullptr,
                                "DLC_TUT_SPRINT", "DLC_TUT_SPRINT_EXIT", "DLC_TUT_MK_WEAK", "DLC_TUT_MK_WEAK_EXIT",
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
constexpr uint32_t kTutorialDomain = 0x9f36e49d, kNameDomain = 0xbd56f760;

uint32_t Crc32(const char* s) {
  uint32_t c = 0xFFFFFFFFu;
  for (; *s; s++) {
    c ^= (uint8_t)*s;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return ~c;
}

const wchar_t* Text(int idx, uint32_t lang) {
  const wchar_t* eng = nullptr;
  for (const UiString& s : kStrings) {
    if (s.idx != idx) continue;
    if ((uint32_t)s.lang == lang) return s.text;
    if (s.lang == 1) eng = s.text;
  }
  return eng;
}

// ---- rulebook ----------------------------------------------------------------------------------------------
constexpr uint32_t kRulebookId = 0xe2fd808a;
constexpr uint32_t kAddonId = 0xe2fd8089;
constexpr uint32_t kGraphId = 0x14a38039;  // DLCGraphAddon: rulebook 0xe2fd808a -> graph 0x14a38039 (TutorialGraph)

typedef void*(__thiscall* ObjFindFn)(void* objMgr, uint32_t id);
void* ObjById(uint32_t id) {
  void* om = *(void**)Sym("g_ObjectManagerPtr");
  return om && id ? ((ObjFindFn)Sym("ObjMgrFind"))(om, id) : nullptr;
}

const char* ClassOf(uint32_t v) {  // class name of the engine object at v (vtbl slot 5 = GetDesc), or ""
  if (v < 0x10000 || (v & 3)) return "";
  __try {
    uint32_t vt = *(uint32_t*)v;
    if (vt < 0xD00000 || vt > 0xEF0000) return "";
    uint32_t fn = ((uint32_t*)vt)[5];
    if (fn < 0x401000 || fn > 0xD00000) return "";
    auto* d = ((ClassDesc * (__thiscall*)(uint32_t))fn)(v);
    return d && d->name ? d->name : "";
  } __except (EXCEPTION_EXECUTE_HANDLER) { return ""; }
}

enum Mode { kApply, kDiag, kOff };
Mode g_mode = kApply;
int g_tick;

typedef void(__thiscall* VoidFn)(void*);
typedef void*(__thiscall* HandleByIdFn)(void* registry, uint32_t id, uint32_t flag);
typedef void*(__thiscall* HandleOfFn)(void* registry, void* obj);
typedef void(__thiscall* StrAllocFn)(void* slot, uint32_t len);

constexpr uint32_t kComponentId = 0x8c450373;  // DLCWorldComponent: exists while the DLC world is loaded

// The addon and its rulebook are only referenced from opaque blobs (DLCWorldComponent, DLCGraphAddon), so after the
// DLCWorld entry loads nothing keeps them alive and the engine drops them. The TU's DLCWorldComponent holds a handle to
// every addon, the addon one to its rulebook; we hold strong handles to both (as dlcworld.cpp does for the mission).
void* g_hold[2];
bool g_holdDone;
void Hold() {
  g_holdDone = true;
  if (GetFileAttributesA("DataPC_DLCWorld.forge") == INVALID_FILE_ATTRIBUTES) return;
  auto get = (HandleByIdFn)Sym("LoadedObj_GetHandleById");
  g_hold[0] = get((void*)Sym("g_LoadedObjRegistry"), kAddonId, 0);
  g_hold[1] = get((void*)Sym("g_LoadedObjRegistry"), kRulebookId, 0);
  Log("hints: holding handles %p (addon %08x) %p (rulebook %08x)", g_hold[0], kAddonId, g_hold[1], kRulebookId);
}
void Unhold() {
  for (void*& h : g_hold) {
    if (h) ((VoidFn)Sym("Handle_Release"))(&h);
    h = nullptr;
  }
  g_holdDone = false;
}

// Handle slot: takes a reference on obj's handle record and drops the old one (engine 0x5CE260 pattern).
void SetHandle(uint8_t* slot, void* obj) {
  void* h = ((HandleOfFn)Sym("LoadedObj_HandleOf"))((void*)Sym("g_LoadedObjRegistry"), obj);
  void* old = *(void**)slot;
  *(void**)slot = h;
  ((VoidFn)Sym("Handle_Release"))(&old);
}

// Packed array {data, count | capacity << 14 | flags << 28}; elements are handle records ({object, refcount, flags}).
struct HArray { void** data; uint32_t packed; };
constexpr uint32_t kRuleBookArray = 0x40;  // Graph + 0x40 = the embedded GraphRuleBook (+8) array at +0x38 (see below)
void* g_block;  // the data block we allocated for that array
uint8_t* g_graph;
uint8_t* g_rb;
bool g_applied;

// Graph::AddRuleBook (TU 0x82444730): rulebook+0x18 = handle(graph); handle(rulebook) -> the array at +0x38 of the
// embedded rulebook (graph+8). The PC GraphRuleBook code (0x9BA8F0 etc.) walks that array like the static one at +0x20.
bool AddRuleBook(uint8_t* graph, uint8_t* rb) {
  auto* a = (HArray*)(graph + kRuleBookArray);
  uint32_t n = a->packed & 0x3fff, cap = (a->packed >> 14) & 0x3fff;
  for (uint32_t i = 0; i < n; i++)
    if (*(void**)a->data[i] == rb) return false;  // already there
  void* h = ((HandleOfFn)Sym("LoadedObj_HandleOf"))((void*)Sym("g_LoadedObjRegistry"), rb);
  if (n >= cap) {
    uint32_t ncap = cap ? cap * 2 : 4;
    void* blk = nullptr;
    ((StrAllocFn)Sym("String_Alloc"))(&blk, ncap * 4 - 1);
    if (!blk) { ((VoidFn)Sym("Handle_Release"))(&h); return false; }
    memcpy(blk, a->data, n * 4);
    if (g_block && a->data == g_block) ((StrAllocFn)Sym("String_Alloc"))(&g_block, 0);
    g_block = blk;
    a->data = (void**)blk;
    a->packed = (a->packed & 0xF0000000) | (ncap << 14) | n;
  }
  a->data[n] = h;
  a->packed = (a->packed & ~0x3fffu) | (n + 1);
  SetHandle(rb + 0x18, graph);
  return true;
}

// Graph::RemoveRuleBook (TU 0x8244BDD8): rulebook vtbl+0x34 (reset), then drop its handle from the array.
void RemoveRuleBook(uint8_t* graph, uint8_t* rb) {
  auto* a = (HArray*)(graph + kRuleBookArray);
  uint32_t n = a->packed & 0x3fff;
  for (uint32_t i = 0; i < n; i++) {
    void* h = a->data[i];
    if (*(void**)h != rb) continue;
    (*(VoidFn**)rb)[13](rb);
    memmove(&a->data[i], &a->data[i + 1], (n - i - 1) * 4);
    a->packed = (a->packed & ~0x3fffu) | (n - 1);
    ((VoidFn)Sym("Handle_Release"))(&h);
    break;
  }
  if (!(a->packed & 0x3fff) && g_block && a->data == g_block) {  // restore the empty array the engine created
    a->data = nullptr;
    a->packed &= 0xF0000000;
    ((StrAllocFn)Sym("String_Alloc"))(&g_block, 0);
  }
}

void TryApply() {
  if (!g_holdDone) Hold();
  void* comp = ObjById(kComponentId);
  if (g_applied) {
    if (comp) return;
    Log("hints: DLC world unloaded, removing the rulebook from the TutorialGraph");
    RemoveRuleBook(g_graph, g_rb);
    g_applied = false;
    Unhold();
    return;
  }
  void* addon = ObjById(kAddonId);
  static int polls;
  if (++polls % 40 == 1 && polls < 800)
    Log("hints: poll %d component %p addon %p rulebook %p graph %p", polls, comp, addon, ObjById(kRulebookId), ObjById(kGraphId));
  if (!comp || !addon) return;
  uint32_t len;
  const uint8_t* b = DlcOpaqueBlob(addon, &len);
  if (!b || len < 12) return;
  uint32_t rbId, graphId;
  memcpy(&rbId, b, 4);
  memcpy(&graphId, b + 4, 4);
  auto* rb = (uint8_t*)ObjById(rbId);
  auto* graph = (uint8_t*)ObjById(graphId);
  if (!rb || !graph || rbId != kRulebookId || graphId != kGraphId) return;
  if (g_mode == kDiag) { g_mode = kOff; Log("hints: diag: graph %p rulebook %p addon %p", graph, rb, addon); return; }
  g_graph = graph;
  g_rb = rb;
  g_applied = AddRuleBook(graph, rb);
  Log("hints: rulebook %08x %s TutorialGraph %08x (graph %p, rulebook %p)", rbId, g_applied ? "added to" : "NOT added to", graphId, graph, rb);
}

}  // namespace

const wchar_t* DlcUiText(uint32_t domain, uint32_t crc, uint32_t lang) {
  if (domain == kTutorialDomain) {
    for (int i = 0; i < 24; i++)
      if (kNames[i] && Crc32(kNames[i]) == crc) return Text(i, lang);
  } else if (domain == kNameDomain) {
    for (int i = 1; i <= 11; i++) {
      char code[8];
      sprintf(code, "X%02X", i);
      if (Crc32(code) == crc) return Text(12 + i, lang);
    }
  }
  return nullptr;
}

void HintsTick() {
  if (g_mode == kOff || (++g_tick & 15)) return;
  static bool init;
  if (!init) {
    init = true;
    if (const char* m = getenv("REPOP_HINTS")) g_mode = !strcmp(m, "diag") ? kDiag : !strcmp(m, "0") ? kOff : kApply;
  }
  if (g_mode == kOff) return;
  TryApply();
}

namespace {
typedef BOOL(WINAPI* PeekFn)(LPMSG, HWND, UINT, UINT, UINT);
PeekFn g_peek;
// Main-thread tick: the game's message pump runs every frame (NameMapFind is too rare to poll from).
BOOL WINAPI PeekHook(LPMSG m, HWND w, UINT a, UINT b, UINT c) {
  HintsTick();
  return g_peek(m, w, a, b, c);
}
}  // namespace

void InstallHintsHooks() {
  g_peek = (PeekFn)HookIat("USER32.dll", "PeekMessageA", (void*)&PeekHook, nullptr);
  Log("hints: frame tick %s", g_peek ? "ok" : "FAILED");
}
