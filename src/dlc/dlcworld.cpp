// Epilogue world registration + forge-lifetime diagnostics. See notes/pc_engine_map.md section 6.
//  * WorldList_Add: appends {"DLCWorld", 0x60ae0000} to the WorldManager's world list ([0xF0E868]+0x1C,
//    packed count at +0x20) just before LoadWorlds, so /world:DLCWorld resolves by name.
//  * ForgeClose hook: logs every forge close (name, refcount before) since auto-mount opens each forge
//    and then closes it again (refcount 1 -> 0 drops it from the open list).
//  * WorldRegionMount hook: logs the id given to PC%s_%s forge mounting and the name 0x96AE00 returns.
//  * Epilogue start: with /world:DLCWorld on the command line (scimitar.ini [PC] COMMANDLINE), sets the DLC_Root
//    mission once it has loaded and presses New Game through the front end (no click). See ArmDlcStart.
#include "dlc/dlcworld.h"
#include "ui/bonus.h"
#include "core/diag.h"
#include "core/engine.h"
#include "dlc/graphs.h"
#include "dlc/forgeread.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/routelog.h"
#include "fight/settings.h"
#include "dlc/streams.h"
#include "fight/walls.h"
#include "fight/duel.h"
#include "world/energize.h"
#include <windows.h>
#include <cstring>
#include <cstdlib>
#include <intrin.h>
#include <cstdio>
#include <vector>
#include <algorithm>

namespace {

constexpr uint32_t kDlcWorldId = 0x60ae0000;
constexpr uint32_t kDlcWorldIdAlt = 0x60ae0000;
const char kDlcWorldName[] = "DLCWorld";
constexpr uint32_t kDlcMissionId = 0xd3258002;  // DLC_Root

struct WorldEntry {
  const char* name;
  uint32_t id;
};

void WorldListAdd() {
  uint8_t* wm = *(uint8_t**)Sym("g_WorldManagerPtr");
  if (!wm) {
    Log("worldlist: WorldManager not created yet");
    return;
  }
  auto** data = (WorldEntry**)(wm + 0x1C);
  uint32_t* packed = (uint32_t*)(wm + 0x20);
  uint32_t n = *packed & 0x3fff;
  for (uint32_t i = 0; i < n; i++)
    if ((*data)[i].id == kDlcWorldId) {
      Log("worldlist: already present");
      return;
    }
  // The WorldManager destructor frees every name and then the array with the engine allocator, so both must come
  // from it (a DLL string / HeapAlloc block crashed the game on quit). String_Alloc (0x4F81B0, thiscall on a
  // char* slot: frees the old block, allocates len + 1 bytes) is the engine's plain alloc/free.
  typedef void(__thiscall * StrAllocFn)(void* slot, uint32_t len);
  auto strAlloc = (StrAllocFn)Sym("String_Alloc");
  WorldEntry* nd = nullptr;
  strAlloc(&nd, (n + 1) * sizeof(WorldEntry) - 1);
  if (!nd) {
    Log("worldlist: allocation failed");
    return;
  }
  memcpy(nd, *data, n * sizeof(WorldEntry));
  char* name = nullptr;
  strAlloc(&name, sizeof kDlcWorldName - 1);
  if (!name) {
    strAlloc(&nd, 0);
    Log("worldlist: allocation failed");
    return;
  }
  memcpy(name, kDlcWorldName, sizeof kDlcWorldName);
  nd[n] = {name, kDlcWorldId};
  WorldEntry* old = *data;
  *data = nd;
  strAlloc(&old, 0);  // frees the old array (len 0: no new block)
  *packed = (n + 1) | ((n + 1) << 14) | (*packed & 0xF0000000);
  Log("worldlist: added %s %08x (count %u -> %u)", kDlcWorldName, kDlcWorldId, n, n + 1);
}

void ArmDlcStart(uint8_t* settings);
bool g_active;                 // see EpilogueActive
uint8_t g_baseWorlds[0x5000];  // settings block with the world list of the start of the game
uint32_t g_baseMission;        // the mission it started with (pop0_root)
bool g_autoStart;              // /world:DLCWorld on the command line (tests): start without the menu
typedef void(__cdecl* LoadWorldsFn)(void* settings, int flag);
LoadWorldsFn g_loadWorlds;
void __cdecl LoadWorldsHook(void* settings, int flag) {
  WorldListAdd();
  ArmDlcStart((uint8_t*)settings);
  g_loadWorlds(settings, flag);
  if (g_active) return;
  // For SelectGame: +0x798 number of worlds, then entries of 0x208 bytes {char name[0x200], u32 id, u8 default}. The default
  // world (POP0WORLD) was filled in by the call.
  memcpy(g_baseWorlds + 0x798, (uint8_t*)settings + 0x798, 4 + 2 * 0x208);
  Log("base worlds: %u, first '%.32s' %08x", *(uint32_t*)(g_baseWorlds + 0x798), (char*)g_baseWorlds + 0x79c,
      *(uint32_t*)(g_baseWorlds + 0x99c));
}

typedef void(__thiscall* ForgeCloseFn)(uint8_t* mgr, uint32_t handle);
ForgeCloseFn g_forgeClose;
void __fastcall ForgeCloseHook(uint8_t* mgr, void*, uint32_t handle) {
  const char* name = "?";
  int rc = -1;
  uint32_t n = *(uint32_t*)(mgr + 0xA4) & 0x3fff;
  auto** ents = *(uint8_t***)(mgr + 0xA0);
  for (uint32_t i = 0; i < n; i++)
    if (*(uint32_t*)(ents[i] + 4) == handle) {
      name = *(const char**)ents[i] ? *(const char**)ents[i] : "?";
      rc = *(int*)(ents[i] + 0x28);
    }
  Log("ForgeClose(handle %u = %s) rc %d -> %d  ret=%08x", handle, name, rc, rc - 1, (unsigned)(uintptr_t)_ReturnAddress());
  g_forgeClose(mgr, handle);
}

typedef int(__cdecl* RegionMountFn)(uint32_t id);
RegionMountFn g_regionMount;
typedef const char*(__thiscall* RegionNameFn)(void* wm, uint32_t id);
int __cdecl RegionMountHook(uint32_t id) {
  void* wm = *(void**)Sym("g_WorldManagerPtr");
  Log("RegionMount(id %08x) name=%s", id, wm ? ((RegionNameFn)Sym("RegionName"))(wm, id) : "?");
  RouteEvent("region", "%08x", id);
  return g_regionMount(id);
}

// 0x95C3A0 mounts "PC_lod" (Data%s_lod.forge); mount the DLC lod forge right after it, the same way
// (vtbl+0x38 ForgeAvailable, then vtbl+0x3C OpenForge with the same flags/arguments).
// ---- LOD requests for DLC entries ----
// The LOD system knows only one forge: it queues every LOD read on the PC_lod handle. On the 360 the update
// registers lod_dlc with the LOD system; here the DLL only opens the forge. A read of an entry that exists only in
// lod_dlc (ACT_King_Cor, Hunter, Big_Defense) was queued against DataPC_lod's file, and the loader then waited
// forever for its bytes (0x51C0C0 polls every 50 ms with no timeout): the "Please wait" hang after Quit to main
// menu (ACT_King_Cor is requested there) and likely the arena enemy (Big_Defense) that never appeared.
// The read is queued by BigFile vtbl+0x80 (0x519320, thiscall(handle, id, slot): forge = 0x4F9CF0(handle), then
// slot[mgr+0xC8+slot*0x100].Enqueue(id, forge->file)), which also takes a reference on that forge. The reference
// is dropped by the ForgeClose after LoadEntry, on LoadEntry's handle argument, so LoadEntryHook redirects that
// argument too: redirecting only the queue left PC_lod one reference short, it closed, and the next LOD read
// crashed in the forge lookup (0x4F9D30). The vtable slot is replaced at mount.
uint32_t g_lodDlcHandle = 0xffffffff;
std::vector<uint32_t> g_lodDlcIds;  // sorted entry ids of DataPC_lod_dlc.forge, minus GlobalMetaFile (0x10)

void RememberLodDlc(uint32_t handle) {
  g_lodDlcHandle = handle;
  for (const auto& e : ForgeObjects::List("DataPC_lod_dlc.forge", ""))
    if (e.id != 0x10) g_lodDlcIds.push_back(e.id);
  std::sort(g_lodDlcIds.begin(), g_lodDlcIds.end());
  Log("lod_dlc: %u entries redirected from PC_lod", (unsigned)g_lodDlcIds.size());
}

const char* ForgeNameOf(uint32_t handle) {
  auto* mgr = *(uint8_t**)Sym("g_BigFileMgrPtr");
  if (!mgr) return nullptr;
  uint32_t n = *(uint32_t*)(mgr + 0xA4) & 0x3fff;
  auto** ents = *(uint8_t***)(mgr + 0xA0);
  for (uint32_t i = 0; i < n; i++)
    if (*(uint32_t*)(ents[i] + 4) == handle) return *(const char**)ents[i];
  return nullptr;
}

uint32_t RedirectLodEntry(uint32_t id, uint32_t handle) {
  if (g_lodDlcHandle == 0xffffffff || handle == g_lodDlcHandle) return handle;
  if (!std::binary_search(g_lodDlcIds.begin(), g_lodDlcIds.end(), id)) return handle;
  const char* name = ForgeNameOf(handle);
  if (!name || _stricmp(name, "PC_lod")) return handle;
  Log("lod_dlc: entry %08x: %s handle %u -> lod_dlc handle %u", id, name, handle, g_lodDlcHandle);
  return g_lodDlcHandle;
}

typedef void(__thiscall* QueueReadFn)(void* mgr, uint32_t handle, uint32_t id, uint32_t slot);
QueueReadFn g_queueRead;
void __fastcall QueueReadHook(void* mgr, void*, uint32_t handle, uint32_t id, uint32_t slot) {
  g_queueRead(mgr, RedirectLodEntry(id, handle), id, slot);
}

void HookQueueRead(void* mgr) {
  void** slot = &(*(void***)mgr)[0x80 / 4];
  if (g_queueRead || *slot == (void*)&QueueReadHook) return;
  g_queueRead = (QueueReadFn)*slot;
  void* hook = (void*)&QueueReadHook;
  WriteMem((uintptr_t)slot, &hook, 4);
  Log("lod_dlc: BigFile vtbl+0x80 (queue read, %p) hooked", (void*)g_queueRead);
}

typedef void(__thiscall* LodMountFn)(void* self);
LodMountFn g_lodMount;
typedef uint32_t(__thiscall* AvailFn)(void* mgr, const char* name);
typedef uint32_t(__thiscall* OpenFn)(void* mgr, const char* name, uint32_t a, uint32_t b, uint32_t* handle, uint32_t c, uint32_t d);
void __fastcall LodMountHook(void* self, void*) {
  g_lodMount(self);
  void* mgr = *(void**)Sym("g_BigFileMgrPtr");
  if (!mgr) return;
  void** vt = *(void***)mgr;
  static const char kName[] = "PC_lod_dlc";
  if (!(((AvailFn)vt[0x38 / 4])(mgr, kName) & 0xff)) {
    Log("lod_dlc: forge not available");
    return;
  }
  uint32_t handle = 0;
  uint32_t r = ((OpenFn)vt[0x3C / 4])(mgr, kName, 1, *(uint8_t*)Sym("g_ForgeFlag"), &handle, 0, 0);
  Log("lod_dlc: mounted %s -> %u handle %u", kName, r & 0xff, handle);
  if ((r & 0xff) == 0) {
    RememberLodDlc(handle);
    HookQueueRead(mgr);
  }
}

// Diagnostic: forge entry loads (0x526380, cdecl, 4 args).
typedef void(__cdecl* LoadEntryFn)(uint32_t a, uint32_t b, uint32_t c, uint32_t d);
LoadEntryFn g_loadEntry;
int g_entryLog;
void __cdecl LoadEntryHook(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
  if (!b && d == 0xffffffff) ReplayLoading();
  if (++g_entryLog <= 300) Log("LoadEntry #%d: %08x %08x %08x %08x", g_entryLog, a, b, c, d);
  if (c == 6) LogAddressSpace("  before the DLC entry");  // an area of the Epilogue
  if (g_entryLog > 20 && g_entryLog <= 30) {
    uint32_t* sp = (uint32_t*)&a;
    char buf[400] = "";
    int n = 0, k = 0;
    Section text = ExeSection(".text");
    for (int i = 0; i < 400 && k < 30 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
      if (sp[i] >= text.start && sp[i] < text.end) {
        n += sprintf(buf + n, " %x", sp[i]);
        k++;
      }
    Log("  stack:%s", buf);
  }
  c = RedirectLodEntry(a, c);  // same forge as the queued read (see QueueReadHook)
  g_loadEntry(a, b, c, d);
}

// Diagnostic: mission slot assignment (0xA88F30, thiscall(slot, Handle**), ret 4).
typedef void(__thiscall* SetMissionFn)(void* slot, void** h);
SetMissionFn g_setMission;
void __fastcall SetMissionHook(void* slot, void*, void** h) {
  uint8_t* mgr = *(uint8_t**)Sym("g_MissionMgrPtr");
  uint32_t* hp = h ? (uint32_t*)*h : nullptr;
  Log("SetMission slot=%p (mgr+%x) handle=%p [%08x %08x %08x %08x] ret=%08x", slot, mgr ? (unsigned)((uint8_t*)slot - mgr) : 0, hp,
      hp ? hp[0] : 0, hp ? hp[1] : 0, hp ? hp[2] : 0, hp ? hp[3] : 0, (unsigned)(uintptr_t)_ReturnAddress());
  if (mgr && slot == mgr + 0x28 && hp && hp[3] != kDlcMissionId && !g_baseMission) g_baseMission = hp[3];
  g_setMission(slot, h);
}

// Diagnostic: load requests (0x516810, cdecl 7 args).
typedef void(__cdecl* RequestLoadFn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
RequestLoadFn g_requestLoad;
int g_reqLog;
void __cdecl RequestLoadHook(uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) {
  if (++g_reqLog > 400) {
    g_requestLoad(a, b, c, d, e, f, g);
    return;
  }
  uint32_t* sp = (uint32_t*)&a;
  char buf[400] = "";
  int n = 0, k = 0;
  Section text = ExeSection(".text");
  for (int i = -1; i < 300 && k < 14 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
    if (sp[i] >= text.start && sp[i] < text.end) {
      n += sprintf(buf + n, " %x", sp[i]);
      k++;
    }
  Log("RequestLoad #%d: %08x %08x %08x %08x %08x %08x %08x stack:%s", g_reqLog, a, b, c, d, e, f, g, buf);
  g_requestLoad(a, b, c, d, e, f, g);
}

// 0xA97E80 (vtbl 0xD99F20 slot 119, ctor 0xAA7350): the mission-flow object's "start/restart mission" method.
// It unloads the mission slot (mission manager +0x28), re-reads the slot's mission handle (+0x48), sets it
// again and starts it. New Game goes through it.
typedef void(__thiscall* StartFlowFn)(void* self);
StartFlowFn g_startFlow;
void* g_flowObj;
void __fastcall StartFlowHook(void* self, void*) {
  g_flowObj = self;
  uint32_t* sp = (uint32_t*)&self;
  char buf[300] = "";
  int n = 0, k = 0;
  Section text = ExeSection(".text");
  for (int i = -1; i < 200 && k < 12 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
    if (sp[i] >= text.start && sp[i] < text.end) {
      n += sprintf(buf + n, " %x", sp[i]);
      k++;
    }
  Log("StartMissionFlow this=%p stack:%s", self, buf);
  g_startFlow(self);
}

// Mission slot "start" virtual (slot vtbl +0x58, 0xAA7D80).
typedef void(__thiscall* SlotStartFn)(void* self);
SlotStartFn g_slotStart;
void __fastcall SlotStartHook(void* self, void*) {
  uint32_t* sp = (uint32_t*)&self;
  char buf[300] = "";
  int n = 0, k = 0;
  Section text = ExeSection(".text");
  for (int i = -1; i < 200 && k < 14 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
    if (sp[i] >= text.start && sp[i] < text.end) {
      n += sprintf(buf + n, " %x", sp[i]);
      k++;
    }
  Log("SlotStart this=%p stack:%s", self, buf);
  g_slotStart(self);
}

// Diagnostic: 0x5154A0 thiscall(this, a1, a2, a3) ret 0xC, the producer for the loader queue.
typedef uint8_t(__thiscall* ObjReqFn)(void* self, void* a1, void* a2, void* a3);
ObjReqFn g_objReq;
int g_objReqLog;
uint8_t __fastcall ObjReqHook(void* self, void*, void* a1, void* a2, void* a3) {
  if (++g_objReqLog <= 600) {
    uint32_t v1 = 0, v2 = 0, v3 = 0;
    __try {
      v1 = *(uint32_t*)a1;
      v2 = *(uint32_t*)a2;
      v3 = *(uint32_t*)a3;
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    Log("ObjReq #%d this=%p a1=%p[%08x] a2=%p[%08x] a3=%p[%08x] ret=%08x", g_objReqLog, self, a1, v1, a2, v2, a3, v3,
        (unsigned)(uintptr_t)_ReturnAddress());
  }
  return g_objReq(self, a1, a2, a3);
}

// ---- DLC start trigger: on when the command line (scimitar.ini [PC] COMMANDLINE, or a real one) names
// /world:DLCWorld ----
// The mission object DLC_Root lives inside the DLCWorld forge entry, so /mission: at startup cannot resolve it
// (406EE0 asks for it before that entry has loaded). Instead, once the object exists in memory, do what 406EE0 does
// for /mission: build a handle for the id and assign it to the mission manager's slot (+0x28), whose
// SetMission (0xA88F30) calls the slot's start virtual.
typedef int(WINAPI* PeekFn)(void*, void*, UINT, UINT, UINT);
PeekFn g_peek;
bool g_startDone;
int g_frames;
typedef void*(__thiscall* FindObjFn)(void* mgr, uint32_t id);
typedef void*(__thiscall* HandleByIdFn)(void* registry, uint32_t id, uint32_t flag);

uint32_t* g_dlcHandle;  // strong handle for the mission id, created before its entry loads so the object stays alive

int WINAPI PeekHook(void* msg, void* wnd, UINT a, UINT b, UINT c);
void HoldDlcMission();

// Loads the DLCWorld entry while the game runs (the main menu's Bonus content): the game's own LoadWorlds with a
// settings block that names only that world. Returns when it has loaded.
void LoadDlcWorldNow() {
  static uint8_t settings[0x5000];
  *(uint32_t*)(settings + 0x798) = 1;
  strcpy((char*)settings + 0x79C, kDlcWorldName);
  HoldDlcMission();
  Log("dlc start: loading %s from the menu", kDlcWorldName);
  g_loadWorlds(settings, 0);
  Log("dlc start: %s loaded, handle flags %08x", kDlcWorldName, g_dlcHandle[2]);
}

// Called from the LoadWorlds hook: the command line is parsed by then and the missions (/mission:) are read right
// after it. Settings: world count at +0x798, entries of 0x208 bytes at +0x79C (name first); mission name at +0x450E.
void ArmDlcStart(uint8_t* settings) {
  if (g_dlcHandle || !settings) return;
  uint32_t nworld = *(uint32_t*)(settings + 0x798);
  bool dlc = false;
  for (uint32_t i = 0; i < nworld && i < 10; i++)
    if (!_stricmp((const char*)(settings + 0x79C + i * 0x208), kDlcWorldName)) dlc = true;
  if (!dlc) return;
  // DLC_Root only exists once the DLCWorld entry has loaded, so the game cannot resolve it at startup; we start it
  // ourselves. The front end still needs a valid base mission to run New Game with.
  char* mission = (char*)(settings + 0x450E);
  g_active = g_autoStart = true;
  if (!_stricmp(mission, "DLC_Root")) {
    strcpy(mission, "pop0_root");
    Log("dlc start: /mission:DLC_Root -> pop0_root (DLC_Root is started by the loader)");
  }
  HoldDlcMission();
}

void HoldDlcMission() {
  ArmGraphAddons();
  if (g_dlcHandle) return;
  g_dlcHandle = (uint32_t*)((HandleByIdFn)Sym("LoadedObj_GetHandleById"))((void*)Sym("g_LoadedObjRegistry"), kDlcMissionId, 0);
  Log("dlc start: holding handle %p for %08x", g_dlcHandle, kDlcMissionId);
}

constexpr uint32_t kPreGameMenuClass = 0xe9095210;  // PreGameMenuHandler_m
constexpr uint32_t kStartScreenClass = 0x3d86ec61;  // StartMenuE3Handler_m
typedef uint8_t*(__thiscall* FindMenuFn)(void* unused, uint32_t classId);
void TryStartDlc() {
  if (g_startDone || !g_setMission || !g_dlcHandle) return;
  uint8_t* mm = *(uint8_t**)Sym("g_MissionMgrPtr");
  if (!mm) return;
  ++g_frames;
  bool loaded = (g_dlcHandle[2] & 0x10000000) && g_dlcHandle[0];
  if (!loaded) {
    if (g_frames % 300 == 0)
      Log("dlc start: mission %08x not loaded yet (handle [%08x %08x %08x %08x])", kDlcMissionId, g_dlcHandle[0], g_dlcHandle[1],
          g_dlcHandle[2], g_dlcHandle[3]);
    return;
  }
  // The front end is ready once it shows the start screen (120 frames: without it, as before).
  auto find = (FindMenuFn)Sym("MenuFindHandler");
  uint8_t* pregame = find(nullptr, kPreGameMenuClass);
  uint8_t* page = pregame ? *(uint8_t**)(pregame + 0x1b8) : nullptr;
  if (g_frames < 120 && (!page || page != find(nullptr, kStartScreenClass))) return;
  g_startDone = true;
  void* h = g_dlcHandle;
  Log("dlc start: SetMission(slot %p, handle %p for %08x)", mm + 0x28, h, kDlcMissionId);
  g_setMission(mm + 0x28, &h);
  Log("dlc start: SetMission returned");
}

// ---- No-click "New Game" (front end) ----
// After SetMission the game still sits in the front end; the mission only loads once the menu runs its New Game
// path. The front end is a state machine owned by PreGameMenuHandler_m; its page handlers are found with
// MenuFindHandler (0xAB99D0, thiscall, ecx unused, arg = class id). Its active page is at +0x1B8, and the New Game
// action (0x6E94E0) sets +0x21C = 1. A button press on a page writes page+0x9C = item index and page+0x9A = 1, and
// stops the menu Bink videos (MovieMgr_StopAll on [g_MovieHostPtr]->MovieMgr_Get). The page states only act on a
// press once the page's intro video has finished (PreGame +0x10C/+0x110 = video playing). Same as the clicks:
//   start screen (StartMenuE3Handler_m): item 0 -> state 0x6CC510 fires event 7 -> main menu;
//   main menu (PreGameMainMenuHandler_m): item 0 = New Game -> state 0x6E97D0 calls 0x6E94E0, event 11 ->
//   loading screen; the game manager then loads the set mission.
// The press is repeated every 5 PeekMessage calls (the first stops can come before the video has started).
constexpr uint32_t kMainMenuClass = 0x5bd7a72e;  // PreGameMainMenuHandler_m
typedef void*(__thiscall* MovieMgrGetFn)(void* host);
typedef void(__thiscall* MovieStopAllFn)(void* movieMgr);
bool g_newGameDone;
int g_newGameFrames;

// ---- Test only: Load Game instead of New Game (env UNSEALED_TEST_LOADSAVE = save file name without extension) ----
constexpr uint32_t kLoadGameClass = 0xa8963292;  // PreGameLoadGameMenuHandler_m
char g_testLoad[1024];

// Test only (UNSEALED_TEST_LOADSAVE): load the save named by the variable from the Load Game page.
// The page's press handler (PreGame_LoadPageUpdate, 0x6CC910) stores a pointer to the selected
// name (engine string, first dword char*) in pregame+0x1c8 and posts event 9 to the front-end state
// machine; the loading state then passes the text to SaveMgr_LoadRequest. We do the same after the
// page has been up for a moment (its own button is gated by a list/busy flag we cannot drive).
typedef void(__thiscall* LoadPageUpdateFn)(uint8_t* state);
typedef void(__thiscall* PostEventFn)(void* sm, int ev);
LoadPageUpdateFn g_loadPageUpdate;
struct {
  const char* text;
  void* wide;
} g_testLoadName;
char g_testLoadCur[512];
int g_loadPageFrames;
int g_testLoadTry;  // UNSEALED_TEST_LOADSAVE may list candidates separated by '|'; one per visit of the page
void __fastcall LoadPageUpdateHook(uint8_t* state, void*) {
  if (g_testLoad[0] && g_loadPageFrames >= 0) {
    uint8_t* pregame = *(uint8_t**)(state + 0xc);
    uint8_t* page = *(uint8_t**)(pregame + 0x1b8);
    int f = g_loadPageFrames + 1;
    // The page waits for its intro movie (pregame+0x114 set while it plays); our movie skipping
    // leaves it waiting forever, so clear it.
    if (f == 60 && *(uint32_t*)(pregame + 0x114) == 1) {
      if (void* host = *(void**)Sym("g_MovieHostPtr"))
        if (void* movies = ((MovieMgrGetFn)Sym("MovieMgr_Get"))(host)) ((MovieStopAllFn)Sym("MovieMgr_StopAll"))(movies);
      *(uint32_t*)(pregame + 0x114) = 0;
      Log("test load: cleared page busy flag");
    }
    if (f % 60 == 0 && page) {
      const char* t = *(const char**)(page + 0xa0);
      Log("test load: page busy %08x sel \"%.200s\"", *(uint32_t*)(pregame + 0x114), t && !IsBadReadPtr(t, 1) ? t : "");
    }
  }
  if (g_testLoad[0] && ++g_loadPageFrames > 400) {
    const char* p = g_testLoad;
    for (int i = 0; i < g_testLoadTry && p; i++) p = strchr(p, '|') ? strchr(p, '|') + 1 : nullptr;
    if (p) {
      g_loadPageFrames = -100000;  // reset when the main menu comes back
      g_testLoadTry++;
      size_t n = strcspn(p, "|");
      if (n >= sizeof g_testLoadCur) n = sizeof g_testLoadCur - 1;
      memcpy(g_testLoadCur, p, n);
      g_testLoadCur[n] = 0;
      uint8_t* pregame = *(uint8_t**)(state + 0xc);
      g_testLoadName.text = g_testLoadCur;
      *(void**)(pregame + 0x1c8) = &g_testLoadName;
      Log("test load: loading \"%s\"", g_testLoadCur);
      ((PostEventFn)Sym("StateMachine_PostEvent"))(*(void**)(state + 4), 9);
      return;
    }
  }
  g_loadPageUpdate(state);
}

typedef uint8_t(__thiscall* LoadRequestFn)(void* sm, const char* name, void* cb1, void* cb2);
LoadRequestFn g_loadRequest;
uint8_t __fastcall LoadRequestHook(void* sm, void*, const char* name, void* cb1, void* cb2) {
  Log("save: load request \"%s\" ret=%08x", name ? name : "(null)", (unsigned)(uintptr_t)_ReturnAddress());
  uint8_t r = g_loadRequest(sm, name, cb1, cb2);
  Log("save: load request -> %d", r);

  return r;
}

typedef void(__thiscall* LoadDoneFn)(uint8_t* pregame, uint32_t* res);
LoadDoneFn g_loadDone;
void __fastcall LoadDoneHook(uint8_t* pregame, void*, uint32_t* res) {
  if (res)
    Log("save: load done: %08x %08x %08x %08x | +40 %08x %08x %08x %08x", res[0], res[1], res[2], res[3], res[16], res[17], res[18],
        res[19]);
  g_loadDone(pregame, res);
}

void TryNewGame() {
  static const bool manual = GetEnvironmentVariableA("UNSEALED_MANUAL_MENU", nullptr, 0) != 0;  // test: drive the menus by clicks
  if (!g_startDone || g_newGameDone || manual) return;
  if (++g_newGameFrames % 5) return;
  auto find = (FindMenuFn)Sym("MenuFindHandler");
  uint8_t* pregame = find(nullptr, kPreGameMenuClass);
  if (!pregame) return;
  if (pregame[0x21c]) {
    Log("dlc start: New Game taken by the front end");
    g_newGameDone = true;
    return;
  }
  uint8_t* page = *(uint8_t**)(pregame + 0x1b8);
  if (!page) return;
  const char* which = page == find(nullptr, kStartScreenClass) ? "start screen"
                      : page == find(nullptr, kMainMenuClass)  ? "main menu"
                                                               : nullptr;
  if (page == find(nullptr, kLoadGameClass)) return;
  if (g_loadPageFrames < 0) g_loadPageFrames = 0;  // test load: back on a menu, allow the next candidate
  if (!which) return;
  if (void* host = *(void**)Sym("g_MovieHostPtr"))
    if (void* movies = ((MovieMgrGetFn)Sym("MovieMgr_Get"))(host)) ((MovieStopAllFn)Sym("MovieMgr_StopAll"))(movies);
  int item = g_testLoad[0] && page == find(nullptr, kMainMenuClass) ? 1 : 0;  // main menu item 1 = Load Game
  *(int32_t*)(page + 0x9c) = item;
  page[0x9a] = 1;
  Log("dlc start: press item %d on %s", item, which);
}

// Front-end state "in game" (enter 0x6F25B0) sets the load-on-demand manager's active flag ([0xF0E82C]+0x28) to
// !NewGame: after New Game the base game keeps every on-demand load queued until its opening movie has played. The
// Epilogue has no such movie, so nothing ever released the queue and actors that spawners load on demand (the Mourning
// King, entry 8df08066) never appeared unless a save was loaded. Turn loading on, as for a loaded save.
typedef void(__thiscall* EnterGameFn)(void* state);
EnterGameFn g_enterGame;
void __fastcall EnterGameHook(void* state, void*) {
  MenuShortcutArm(g_active);
  g_enterGame(state);
  uint8_t* mgr = *(uint8_t**)Sym("g_OnDemandMgrPtr");
  if (!g_active || !mgr) return;
  Log("on-demand: entering the game, loading was %s, %u queued", mgr[0x28] ? "on" : "off (New Game)", *(uint32_t*)(mgr + 0x30) & 0x3fff);
  mgr[0x28] = 1;
}

int WINAPI PeekHook(void* msg, void* wnd, UINT a, UINT b, UINT c) {
  MenuShortcutTick();
  GraphAddonsTick();  // also with the base game selected: it takes the rules out again
  SettingsTestTick();
  if (!g_active) {
    DuelTestTick();
    return g_peek(msg, wnd, a, b, c);
  }
  if (g_autoStart) {
    TryStartDlc();
    TryNewGame();
  }
  DuelTick();
  EnergizeTick();
  return g_peek(msg, wnd, a, b, c);
}

}  // namespace

bool EpilogueActive() { return g_active; }

bool EpilogueInstalled() {
  char path[MAX_PATH + 32];
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  char* slash = strrchr(path, '\\');
  strcpy(slash ? slash + 1 : path, "DataPC_DLCWorld.forge");
  return GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES;
}

// After SelectGame the new mission still runs in the state the other game left behind: without a world reset New game shows a
// black screen or starts without its opening. The engine resets the world when a game is quit; do the same for the new mission
// (0x6D9744, 0x6E99A9): turn the mission updates on, end the pause the menu keeps on the world and request the reset. The mission
// starts, with the music of the menu, and is paused again as the start screen does it. A reset under the pause loses the pause:
// the menu stays silent and New game plays for some 3 seconds behind the loading screen.
// Call every frame before New game / Load game, true once the reset is done.
int g_switchFrames = -1;               // frames since the switch, -1: nothing to wait for
void EndMenuPause(uint8_t* pregame) {  // PreGameMenuHandler: +0x1c0 handle of the pause, +0x1c4 it is on
  auto* pause = *(void**)(pregame + 0x1c0);
  if (!pregame[0x1c4] || !pause) return;
  pregame[0x1c4] = 0;
  InterlockedIncrement((volatile LONG*)((uint8_t*)pause + 4));  // released by the callee
  ((void(__thiscall*)(void*, void*))Sym("PauseMgr_End"))(*(void**)Sym("g_PauseMgrPtr"), pause);
}

// The reset drops the objects the front end loads for itself, the sound rules with the menu music among them. The
// engine requests them at start-up and when the player quits to the menu (0x6D9C4B); entering a game unloads them.
void LoadFrontEndObjects() {
  void* mgr = *(void**)Sym("g_FrontEndObjectsPtr");
  uint8_t* onDemand = *(uint8_t**)Sym("g_OnDemandMgrPtr");
  if (!mgr || !onDemand) return;
  ((void(__thiscall*)(void*))Sym("FrontEndObjects_Load"))(mgr);
  onDemand[0x28] = 1;
}

bool SwitchDone(uint8_t* pregame) {
  static bool requested;
  static int running;  // frames since the reset
  if (g_switchFrames < 0) return true;
  if (!g_switchFrames) requested = false, running = 0;
  auto request = Sym("World_RequestReset");  // mov eax, [engine]; or byte [eax+0xe0], 0x10; ret
  if (!request) {
    g_switchFrames = -1;
    return true;
  }
  uint8_t* engine = **(uint8_t***)(request + 1);
  ++g_switchFrames;
  if (!requested) {
    void* h =
        ((HandleByIdFn)Sym("LoadedObj_GetHandleById"))((void*)Sym("g_LoadedObjRegistry"), g_active ? kDlcMissionId : g_baseMission, 0);
    auto* hp = (uint32_t*)h;
    bool loaded = hp && (hp[2] & 0x10000000) && hp[0];
    ReleaseLoaded(h);
    if (loaded && g_switchFrames >= 5) {
      ((void (*)())request)();
      ((void(__cdecl*)(int))Sym("MissionUpdate_Enable"))(1);
      EndMenuPause(pregame);
      requested = true;
    }
  } else if (!(engine[0xe0] & 0x10) && ++running > 3) {
    LoadFrontEndObjects();
    ((void(__thiscall*)(void*))Sym("PreGame_PauseWorld"))(pregame);
    Log("select: world reset done after %d frames", g_switchFrames);
    g_switchFrames = -1;
    return true;
  }
  if (g_switchFrames < 900) return false;
  Log("select: world reset did NOT finish (requested %d)", requested);
  g_switchFrames = -1;
  ((void(__thiscall*)(void*))Sym("PreGame_PauseWorld"))(pregame);
  return true;
}

bool SelectGame(bool epilogue) {
  if (epilogue == g_active) return true;
  uint8_t* mm = *(uint8_t**)Sym("g_MissionMgrPtr");
  if (!mm || !g_setMission || !g_loadWorlds) return false;
  // Story state the Epilogue sets (energize.cpp): the base game gets back what it had.
  static uint32_t region, progress;
  static int fights;  // the same for the fights won, or a new main game would start with the level of the Epilogue's fights
  int* won = FightsWon();
  auto* game = ((uint8_t* (*)())Sym("PopGamePlayMgr_Get"))();
  if (epilogue) {
    auto loaded = [] { return g_dlcHandle && (g_dlcHandle[2] & 0x10000000) && g_dlcHandle[0]; };
    LoadDlcWorldNow();
    if (!loaded()) {
      Log("select: the DLC world did NOT load");
      return false;
    }
    if (game) region = *(uint32_t*)(game + 0x13c), progress = *(uint32_t*)(game + 0x164);
    if (won) fights = *won;
    g_active = true;
    void* h = g_dlcHandle;
    g_setMission(mm + 0x28, &h);
    ReleaseLoaded(h);  // the mission keeps itself loaded while it is set; the world must be able to unload
    g_dlcHandle = nullptr;
  } else {
    // The engine unloaded the base world when the mission changed: load it again, as at startup.
    if (!g_baseMission || !*(uint32_t*)(g_baseWorlds + 0x798)) {
      Log("select: base world unknown");
      return false;
    }
    g_active = false;
    SettingsTick();
    WallsTick();
    g_loadWorlds(g_baseWorlds, 0);
    // Then its mission, which is not part of the world: as the engine's start of the game does (0x406EE0).
    uint8_t* registry = (uint8_t*)Sym("g_LoadedObjRegistry");
    void* base = ((HandleByIdFn)Sym("LoadedObj_GetHandleById"))(registry, g_baseMission, 0);
    if (g_requestLoad && base) g_requestLoad(0, 0xffffffff, g_baseMission, (uint32_t)(uintptr_t)(registry + 0x11c), 0, 0, 0);
    auto* bp = (uint32_t*)base;
    Log("select: base mission %08x flags %08x", g_baseMission, bp ? bp[2] : 0);
    g_setMission(mm + 0x28, &base);
    ReleaseLoaded(base);
    if (game) *(uint32_t*)(game + 0x13c) = region, *(uint32_t*)(game + 0x164) = progress;
    if (won) *won = fights;
    Log("select: story region %08x, progress %u, %d fights won", region, progress, fights);
  }
  g_switchFrames = 0;  // SwitchDone
  DuelForgetArena();
  Log("select: %s", epilogue ? "Epilogue" : "base game");
  return true;
}

void InstallWorldHooks() {
  g_loadWorlds = (LoadWorldsFn)RedirectCall(Sym("LoadWorlds_Call"), (void*)&LoadWorldsHook);
  g_regionMount = (RegionMountFn)RedirectCall(Sym("WorldRegionMount_Call"), (void*)&RegionMountHook);
  static const uint8_t kCloseProlog[] = {0x53, 0x56, 0x8B, 0xF1, 0x8D, 0x9E, 0xA8, 0x00, 0x00, 0x00};
  g_forgeClose = (ForgeCloseFn)Detour(Sym("ForgeClose"), (void*)&ForgeCloseHook, 10, kCloseProlog);
  g_loadEntry = (LoadEntryFn)Detour(Sym("LoadEntry"), (void*)&LoadEntryHook, 5, nullptr);
  static const uint8_t kSmProlog[] = {0x51, 0x53, 0x56, 0x8B, 0xF1, 0x8D, 0x5E, 0x2C};
  g_setMission = (SetMissionFn)Detour(Sym("SetMissionSlot"), (void*)&SetMissionHook, 8, kSmProlog);
  g_requestLoad = (RequestLoadFn)Detour(Sym("RequestLoad"), (void*)&RequestLoadHook, 8, nullptr);
  g_startFlow = (StartFlowFn)Detour(Sym("StartMissionFlow"), (void*)&StartFlowHook, 5, nullptr);
  g_slotStart = (SlotStartFn)Detour(Sym("SlotStart"), (void*)&SlotStartHook, 9, nullptr);
  static const uint8_t kOrProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
  g_objReq = (ObjReqFn)Detour(Sym("ObjLoadReq"), (void*)&ObjReqHook, 6, kOrProlog);
  g_lodMount = (LodMountFn)Detour(Sym("LodMount"), (void*)&LodMountHook, 7, nullptr);
  g_peek = (PeekFn)HookIat("USER32.dll", "PeekMessageA", (void*)&PeekHook, nullptr);
  if (!g_peek) Log("world hooks: FAILED (no PeekMessageA import)");
  g_enterGame = (EnterGameFn)Detour(Sym("PreGame_EnterGame"), (void*)&EnterGameHook, 5, nullptr);
  if (!g_enterGame) Log("PreGame_EnterGame hook FAILED");
  InstallStreamHooks();
  if (GetEnvironmentVariableA("UNSEALED_TEST_LOADSAVE", g_testLoad, sizeof g_testLoad) >= sizeof g_testLoad) g_testLoad[0] = 0;
  if (g_testLoad[0]) Log("test: UNSEALED_TEST_LOADSAVE=%s (Load Game instead of New Game)", g_testLoad);
  if (g_testLoad[0]) {
    g_loadRequest = (LoadRequestFn)Detour(Sym("SaveMgr_LoadRequest"), (void*)&LoadRequestHook, 10, nullptr);
    g_loadDone = (LoadDoneFn)Detour(Sym("PreGame_LoadDone"), (void*)&LoadDoneHook, 7, nullptr);
    g_loadPageUpdate = (LoadPageUpdateFn)Detour(Sym("PreGame_LoadPageUpdate"), (void*)&LoadPageUpdateHook, 5, nullptr);
  }
  Log("LodMount hook %s", g_lodMount ? "ok" : "FAILED");
  Log("world hooks: LoadWorlds %s, RegionMount %s, ForgeClose %s", g_loadWorlds ? "ok" : "FAILED", g_regionMount ? "ok" : "FAILED",
      g_forgeClose ? "ok" : "FAILED");
}
