// Graph addons of the Epilogue.
//
// The base game decides what to say, which music to play and which hints and effects to show with rule graphs. The DLC
// brings DLCGraphAddon objects, each with a GraphRuleBook and some variables for one graph of the base game. The title
// update attaches them when the DLC world loads (DLCGraphAddon vtable +0x38 = 0x821B0000: Graph::AddRuleBook 0x82444730,
// then the variables whose object is not in the graph yet) and removes them with it (+0x3C). PC has no such class, the
// addon is an opaque object here, so without this code the Prince and Elika do not talk during play.
//
// A rule finds its variable through a handle by object id, so creating the variable under its id is enough to connect it.
// It also goes into the graph's array because Graph::Reset (vtable slot 12, 0x96BEA0) resets the variables listed there.
#include "graphs.h"
#include "actions.h"
#include "classes.h"
#include "dlcworld.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kComponentId = 0x8c450373;  // DLCWorldComponent: exists while the DLC world is loaded
constexpr uint32_t kGraphVariable = 0xd74a1b74;
constexpr int kMaxVars = 4;

// Packed array {data, count | capacity << 14 | flags << 28}.
struct PArray { void** data; uint32_t packed; };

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
typedef void*(__cdecl* CreateFn)(uint32_t objId, void* mem);

void* ObjById(uint32_t id) {
  void* om = *(void**)Sym("g_ObjectManagerPtr");
  return om && id ? ((ObjFindFn)Sym("ObjMgrFind"))(om, id) : nullptr;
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
void Hold() {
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
    if (v[0] || cls != kGraphVariable) { Log("graphs: %s: variable %u is not a GraphVariable", a.what, i); continue; }
    void* var = ObjById(id);
    // Not ClassManager::CreateObject: outside of a load that hands out the loader's scratch memory. The class's create
    // function allocates from the heap, which the graph's destructor expects.
    if (!var) var = ((CreateFn)FindClass(cls)->create)(id, nullptr);
    if (!var) { Log("graphs: %s: cannot create variable %08x", a.what, id); continue; }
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

// Graph::RemoveRuleBook (TU 0x8244BDD8): rulebook vtable +0x34 (reset), then drop its handle from the array.
void Remove(Addon& a) {
  if (ObjById(a.graphId) != a.graph) { a.applied = false; return; }  // the graph is gone
  PArray* r = RuleBooks(a.graph);
  for (uint32_t i = 0; i < (r->packed & 0x3fff); i++) {
    void* h = r->data[i];
    if (*(void**)h != a.rulebook) continue;
    (*(VoidFn**)a.rulebook)[13](a.rulebook);
    EraseAt(r, i);
    Release(h);
    break;
  }
  PArray* v = Variables(a.graph);
  for (void*& var : a.vars) {
    for (uint32_t i = 0; var && i < (v->packed & 0x3fff); i++)
      if (v->data[i] == var) { EraseAt(v, i); break; }
    var = nullptr;
  }
  a.applied = false;
}

// A graph's reset (loading a save, new game) empties the dynamic array: GraphRuleBook vtable slot 13, 0x9AC520.
void Reattach(Addon& a) {
  if (ObjById(a.graphId) != a.graph) { a.applied = false; return; }  // a new graph: applied again by the next tick
  PArray* r = RuleBooks(a.graph);
  for (uint32_t i = 0; i < (r->packed & 0x3fff); i++)
    if (*(void**)r->data[i] == a.rulebook) return;
  Append(r, HandleOf(a.rulebook));
  static int n;
  if (n++ < 40) Log("graphs: %s: graph was reset, rulebook added again", a.what);
}

void Tick() {
  bool loaded = ObjById(kComponentId) != nullptr;
  static bool held;  // the DLC world was there: let go of its objects once it is unloaded
  if (loaded) held = true;
  if (loaded && EpilogueActive()) {
    for (Addon& a : g_addons)
      if (a.applied) Reattach(a);
      else if (!a.failed) Apply(a);
    return;
  }
  bool any = false;
  for (Addon& a : g_addons)
    if (a.applied) Remove(a), any = true;
    else a.failed = false;
  if (any) Log("graphs: addons removed (%s)", loaded ? "base game selected" : "DLC world unloaded");
  if (loaded || !held) return;
  held = false;
  for (Addon& a : g_addons)
    for (void*& h : a.hold) Release(h);
  ReleaseDlcActions();
  Hold();  // for the next time the DLC world loads
}

bool g_armed;

}  // namespace

void ArmGraphAddons() {
  const char* m = getenv("REPOP_GRAPHS");  // =0: test without the addons
  if (g_armed || (m && !strcmp(m, "0"))) return;
  Hold();
  g_armed = true;
}

void GraphAddonsTick() {
  static int tick;
  if (g_armed && !(++tick & 15)) Tick();
}
