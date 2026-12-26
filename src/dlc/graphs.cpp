// Graph addons of the Epilogue.
//
// The base game decides what to say, which music to play and which hints and effects to show with rule graphs. The DLC
// brings DLCGraphAddon objects, each with a GraphRuleBook and some variables for one graph of the base game. The title
// update attaches them when the DLC world loads (DLCGraphAddon vtable +0x38 = 0x821B0000: Graph::AddRuleBook 0x82444730,
// then the variables whose object is not in the graph yet) and removes them with it (+0x3C). PC has no such class, the
// addon is an opaque object here, so without this code the Prince and Elika do not talk during play.
//
// When: the engine calls slot +0x3C of every world component at the start of each frame (TU 82197920, PC 0x84D540), before the
// graphs run. The TU's DLCWorldComponent (82189DC8) adds the rule books there if they are not in, so also in the frame of a world
// reset. Adding them later leaves the graphs without them for some frames after each reset.
//
// A rule finds its variable through a handle by object id, so creating the variable under its id is enough to connect it.
// It also goes into the graph's array because Graph::Reset (vtable slot 12, 0x96BEA0) resets the variables listed there.
#include "dlc/graphs.h"
#include "fight/actions.h"
#include "dlc/classes.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {

constexpr uint32_t kComponentId = 0x8c450373;  // DLCWorldComponent: exists while the DLC world is loaded
constexpr uint32_t kGraphVariable = 0xd74a1b74;
constexpr int kMaxVars = 4;

// Packed array {data, count | capacity << 14 | flags << 28}.
struct PArray {
  void** data;
  uint32_t packed;
};

struct Addon {
  const char* what;
  uint32_t id, rulebookId, graphId;
  void* hold[2 + kMaxVars];
  uint8_t *graph, *rulebook;
  void* vars[kMaxVars];
  bool applied, failed;
};
// The fifth addon, 0xe6128005 (achievements), is left out: its PopAchievement* conditions are only stand-ins on PC.
Addon g_addons[] = {
    {"hints", 0xe2fd8089, 0xe2fd808a, 0x14a38039},
    {"dialogue", 0xc2da006f, 0xc2da0070, 0x0d4bc26a},
    {"music", 0xab5d411f, 0xab5d411b, 0xda22e3a4},
    {"effects", 0xd2b90002, 0xb3244018, 0x6fab4001},
};

typedef void(__thiscall* VoidFn)(void*);
typedef void*(__thiscall* ObjFindFn)(void* objMgr, uint32_t id);
typedef void*(__thiscall* HandleByIdFn)(void* registry, uint32_t id, uint32_t flag);
typedef void*(__thiscall* HandleOfFn)(void* registry, void* obj);
typedef void(__thiscall* PtrAddFn)(void* array, void** elem, void* allocator);
typedef void(__thiscall* RemoveBookFn)(void* graph, void* rulebook);
typedef void*(__cdecl* CreateFn)(uint32_t objId, void* mem);

void* ObjById(uint32_t id) {
  void* om = *(void**)Sym("g_ObjectManagerPtr");
  return om && id ? ((ObjFindFn)Sym("ObjMgrFind"))(om, id) : nullptr;
}
uint32_t ObjId(const void* obj) {  // obj+4 = packed handle index, see 0x513AD0; only for the log
  uint32_t v = obj ? (((const uint32_t*)obj)[1] & 0xe3ffffff) - 1 : 0xffffffff;
  if (v == 0xffffffff) return 0;
  auto* tab = *(uint8_t***)((uint8_t*)Sym("g_LoadedObjRegistry") + 0x70);
  auto* h = (uint32_t*)(tab[(v >> 14) * 3] + (v & 0x3fff) * 16);
  return h[0] == (uint32_t)(uintptr_t)obj ? h[3] : 0;
}
void* HandleById(uint32_t id) { return ((HandleByIdFn)Sym("LoadedObj_GetHandleById"))((void*)Sym("g_LoadedObjRegistry"), id, 0); }
void* HandleOf(void* obj) { return ((HandleOfFn)Sym("LoadedObj_HandleOf"))((void*)Sym("g_LoadedObjRegistry"), obj); }
void Release(void*& h) {
  if (h) ((VoidFn)Sym("Handle_Release"))(&h);
  h = nullptr;
}

// The engine's own append: the graph frees its arrays when the game ends, so a block must come from the array allocator.
void Append(PArray* a, void* v) { ((PtrAddFn)Sym("PtrArray_Add"))(a, &v, nullptr); }
void EraseAt(PArray* a, uint32_t i) {
  uint32_t n = a->packed & 0x3fff;
  memmove(&a->data[i], &a->data[i + 1], (n - i - 1) * 4);
  a->packed = (a->packed & ~0x3fffu) | (n - 1);
}
PArray* RuleBooks(uint8_t* graph) { return (PArray*)(graph + 0x40); }  // embedded GraphRuleBook (+8), dynamic array (+0x38)
PArray* Variables(uint8_t* graph) { return (PArray*)(graph + 0x54); }  // IGraphVariable*

// The addon and its rulebook are only referenced from opaque blobs, so nothing keeps them alive after the DLCWorld entry
// has loaded. The title update's DLCWorldComponent holds the addon, which holds its rulebook; we hold both, and must do so
// before the entry loads (the message pump does not run during the first load, so Tick would be too late).
// Also what other files read: DLCGameplaySettingsAddon (settings.cpp), DLCCreditsAddon and its credits (credits.cpp).
constexpr uint32_t kOthers[] = {0xdec10069, 0xe77f4b5e, 0xeaeb1861, 0xe77f4b64, 0xeaeb186f, 0x0d21c001};
void* g_others[sizeof kOthers / sizeof kOthers[0]];
bool g_held;
void Hold() {
  if (g_held) return;
  g_held = true;
  for (int i = 0; uint32_t id : kOthers) g_others[i++] = HandleById(id);
  for (Addon& a : g_addons) a.hold[0] = HandleById(a.id), a.hold[1] = HandleById(a.rulebookId);
  HoldDlcActions();
}

// Addon body: u32 rulebook, u32 graph, u32 n, n * {u8 0 (inline), u32 id, u32 class, f32 value, f32 default}.
void Apply(Addon& a) {
  void* addon = ObjById(a.id);
  auto* rb = (uint8_t*)ObjById(a.rulebookId);
  auto* graph = (uint8_t*)ObjById(a.graphId);
  if (!addon || !rb || !graph) {
    a.failed = true;
    Log("graphs: %s: NOT added: addon %p rulebook %p graph %p", a.what, addon, rb, graph);
    return;
  }
  uint32_t len = 0, head[3] = {};
  const uint8_t* b = DlcOpaqueBlob(addon, &len);
  if (b && len >= 12) memcpy(head, b, 12);
  if (head[0] != a.rulebookId || head[1] != a.graphId || head[2] > kMaxVars || len < 12 + head[2] * 17) {
    Log("graphs: %s: unexpected addon data (%u bytes)", a.what, len);
    a.failed = true;
    return;
  }
  uint32_t nvars = 0;
  for (uint32_t i = 0; i < head[2]; i++) {
    const uint8_t* v = b + 12 + 17 * i;
    uint32_t id, cls;
    memcpy(&id, v + 1, 4), memcpy(&cls, v + 5, 4);
    if (v[0] || cls != kGraphVariable) {
      Log("graphs: %s: variable %u is not a GraphVariable", a.what, i);
      continue;
    }
    void* var = ObjById(id);
    // Not ClassManager::CreateObject: outside of a load that hands out the loader's scratch memory. The class's create
    // function allocates from the heap, which the graph's destructor expects.
    if (!var) var = ((CreateFn)FindClass(cls)->create)(id, nullptr);
    if (!var) {
      Log("graphs: %s: cannot create variable %08x", a.what, id);
      continue;
    }
    memcpy((uint8_t*)var + 8, v + 9, 8);
    Release(a.hold[2 + i]);
    a.hold[2 + i] = HandleOf(var);
    a.vars[i] = var;
    Append(Variables(graph), var);
    nvars++;
  }
  Append(RuleBooks(graph), HandleOf(rb));
  void* old = *(void**)(rb + 0x18);  // rulebook -> its graph
  *(void**)(rb + 0x18) = HandleOf(graph);
  Release(old);
  a.graph = graph, a.rulebook = rb, a.applied = true;
  Log("graphs: %s: rulebook %08x and %u of %u variables added to graph %08x", a.what, a.rulebookId, nvars, head[2], a.graphId);
}

// The engine's Graph::RemoveRuleBook (TU 0x8244BDD8) stops the rules that run, so that what they switched off comes back.
void Remove(Addon& a) {
  if (ObjById(a.graphId) != a.graph) {
    a.applied = false;
    return;
  }  // the graph is gone
  ((RemoveBookFn)Sym("Graph_RemoveRuleBook"))(a.graph, a.rulebook);
  PArray* v = Variables(a.graph);
  for (void*& var : a.vars) {
    for (uint32_t i = 0; var && i < (v->packed & 0x3fff); i++)
      if (v->data[i] == var) {
        EraseAt(v, i);
        break;
      }
    var = nullptr;
  }
  a.applied = false;
}

// A graph's reset (loading a save, new game) empties the dynamic array: GraphRuleBook vtable slot 13, 0x9AC520.
void Reattach(Addon& a) {
  if (ObjById(a.graphId) != a.graph) {
    a.applied = false;
    return;
  }  // a new graph: applied again in the next frame
  PArray* r = RuleBooks(a.graph);
  for (uint32_t i = 0; i < (r->packed & 0x3fff); i++)
    if (*(void**)r->data[i] == a.rulebook) return;
  Append(r, HandleOf(a.rulebook));
  static int n;
  if (n++ < 40) Log("graphs: %s: graph was reset, rulebook added again", a.what);
}

bool g_armed;

// DLCWorldComponent slot 15, every frame.
VoidFn g_componentUpdate;
void __fastcall ComponentUpdate(void* component, void*) {
  g_componentUpdate(component);
  if (!g_armed || !EpilogueActive()) return;
  for (Addon& a : g_addons)
    if (a.applied) Reattach(a);
    else if (!a.failed) Apply(a);
}

void Tick() {
  bool loaded = ObjById(kComponentId) != nullptr;
  static bool held;  // the DLC world was there: let go of its objects once it is unloaded
  if (loaded) held = true;
  if (loaded && EpilogueActive()) return;
  bool any = false;
  for (Addon& a : g_addons)
    if (a.applied) Remove(a), any = true;
    else a.failed = false;
  if (any) Log("graphs: addons removed (%s)", loaded ? "base game selected" : "DLC world unloaded");
  if (loaded || !held) return;
  held = false;
  for (Addon& a : g_addons)
    for (int i = 0; i < 2 + kMaxVars; i++) i < 2 ? ReleaseLoaded(a.hold[i]) : Release(a.hold[i]);
  for (void*& h : g_others) ReleaseLoaded(h);
  ReleaseDlcActions();
  g_held = false;  // held again before the DLC world loads the next time; at once would keep the objects, the engine unloads them later
}

// EnableGraphRuleExecution2: switches a rule on or off (+0x58 graph, +0x5c rule handles) while it runs. New in the TU: with the "restore" flag
// (its +0x68, here the byte left in the object's blob) it remembers the rule's state at the start (8218A720) and puts it back at the end
// (8218A780). PC's class does nothing at the end, so the rules stayed off until the graph was reset.
typedef void(__thiscall* ExecFn)(void* exec);
ExecFn g_ruleStart, g_ruleStop;
uint8_t* RuleToRestore(uint8_t* exec, uint8_t** flags) {
  uint32_t len;
  *flags = (uint8_t*)DlcOpaqueBlob(exec, &len);
  if (!*flags || len != 1 || !**flags) return nullptr;
  for (int off : {0x58, 0x5c}) {
    auto* h = *(uint32_t**)(exec + off);
    if (!h || !(h[2] & 0x10000000) || !h[0]) return nullptr;
    if (off == 0x5c) return (uint8_t*)h[0];
  }
  return nullptr;
}
constexpr uint8_t kRunning = 0x40, kWasOn = 0x80;  // our bits in the flag byte
void __fastcall RuleStart(uint8_t* exec, void*) {
  uint8_t* flags;
  if (uint8_t* rule = RuleToRestore(exec, &flags)) {
    *flags = (*flags & 0x3f) | kRunning | ((rule[0x1c] & 0x10) ? kWasOn : 0);
    Log("graphs: rule %08x: was %s, switched by %08x", ObjId(rule), *flags & kWasOn ? "on" : "off", ObjId(exec));
  }
  g_ruleStart(exec);
}
void __fastcall RuleStop(uint8_t* exec, void*) {
  g_ruleStop(exec);
  uint8_t* flags;
  uint8_t* rule = RuleToRestore(exec, &flags);
  if (!rule || !(*flags & kRunning)) return;
  bool on = *flags & kWasOn;
  *flags &= 0x3f;
  ((void(__thiscall*)(void*, int))Sym("GraphRule_SetEnabled"))(rule, on);
  Log("graphs: rule %08x: %s again", ObjId(rule), on ? "on" : "off");
}

// PlayVocalizationExecution2: a scripted line (its event is at +0x58). PC's parent class sends the event, whose listener (0x7C6100) files the line under
// category 5. The TU puts it into the line queue itself (825FE950 -> 82822398), in category 4 with the flag (+0x88, here the byte left in the object's
// blob) and 0 without. "Is someone talking" (8280E6C0, PC 0x7B5FB0) can leave out each of the categories 1-5 and never sees 0.
typedef void(__thiscall* QueueLineFn)(void* mgr, void* speaker, float priority, void* object, uint32_t line, uint32_t type, int,
                                      int category, int, int, int);
void __fastcall LineStart(uint8_t* exec, void*) {
  uint32_t len;
  const uint8_t* flag = DlcOpaqueBlob(exec, &len);
  void* mgr = *(void**)Sym("g_DialogueMgrPtr");
  if (!mgr) return;
  void* speaker = *(void**)(exec + 0x74);
  if (speaker) speaker = (*(void*(__thiscall***)(void*))speaker)[12](speaker);  // its entity
  uint32_t line = *(uint32_t*)(exec + 0x6c);
  int category = flag && len == 1 && *flag ? 4 : 0;
  static int n;
  if (n++ < 100) Log("graphs: scripted line %08x, speaker %08x, category %d", line, ObjId(speaker), category);
  ((QueueLineFn)Sym("LineQueue_Add"))(mgr, speaker, *(float*)(exec + 0x7c), nullptr, line, *(uint32_t*)(exec + 0x68), 0, category, 0, -1,
                                      6);
}

}  // namespace

void InstallGraphHooks() {
  OverrideDlcVirtual("DLCWorldComponent", 15, (void*)&ComponentUpdate, (void**)&g_componentUpdate);
  OverrideDlcVirtual("PlayVocalizationExecution2", 13, (void*)&LineStart, nullptr);
  OverrideDlcVirtual("EnableGraphRuleExecution2", 13, (void*)&RuleStart, (void**)&g_ruleStart);
  OverrideDlcVirtual("EnableGraphRuleExecution2", 14, (void*)&RuleStop, (void**)&g_ruleStop);
}

void ArmGraphAddons() {
  const char* m = getenv("UNSEALED_GRAPHS");  // =0: test without the addons
  if (m && !strcmp(m, "0")) return;
  Hold();
  g_armed = true;
}

void GraphAddonsTick() {
  static int tick;
  if (g_armed && !(++tick & 15)) Tick();
}
