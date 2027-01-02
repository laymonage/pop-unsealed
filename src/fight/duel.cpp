// Duel arenas and enemy spawning (DLC fights).
// PC duel manager = [g_DuelMgrPtr] (disc-era layout): +0x34 state, +0x40 player handle, +0x2a0 enemy handle,
// +0x760 arena entity handle, +0x764 DuelArenaComponent handle. DuelArenaComponent: +0x18 spawner handle array,
// +0x3c current spawner Entity handle (its NPCSpawner component has the NPC), +0x52 enabled. NPCSpawner: +0x58 spawn request counter, +0x5c spawned NPC handle.
// Handles are {obj, refcount, flags (0x10000000 = loaded), id}.
#include "fight/duel.h"
#include "extras/cutscene.h"
#include "fight/clash.h"
#include "dlc/classes.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "fight/fighters.h"
#include "trainer/trainer.h"
#include "core/log.h"
#include "core/patch.h"
#include "fight/settings.h"
#include "fight/shapeshift.h"
#include "fight/walls.h"
#include <windows.h>
#include <tlhelp32.h>
#include <intrin.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace {

uint8_t* DuelMgr() { return *(uint8_t**)Sym("g_DuelMgrPtr"); }

void* HObj(const void* h) {
  auto* p = (const uint32_t*)h;
  return p && (p[2] & 0x10000000) ? (void*)p[0] : nullptr;
}
void* SlotObj(const uint8_t* slot) { return HObj(*(void* const*)slot); }

// Object id through the loaded-object registry (obj+4 = packed handle index, see 0x513AD0). 0 if unknown.
uint32_t ObjId(const void* obj) {
  if (!obj) return 0;
  __try {
    uint32_t v = (((const uint32_t*)obj)[1] & 0xe3ffffff) - 1;
    if (v == 0xffffffff) return 0;
    uint8_t* reg = (uint8_t*)Sym("g_LoadedObjRegistry");
    auto* tab = *(uint8_t***)(reg + 0x70);
    auto* h = (uint32_t*)(tab[(v >> 14) * 3] + (v & 0x3fff) * 16);
    return h[0] == (uint32_t)(uintptr_t)obj ? h[3] : 0;
  } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

const char* ClassOf(const void* obj) {
  if (!obj) return "-";
  __try {
    auto* d = ((ClassDesc * (__thiscall*)(const void*))(*(void***)obj)[5])(obj);  // slot 5 = GetClassDesc
    return (uintptr_t)d > 0x10000 && d->name ? d->name : "?";
  } __except (EXCEPTION_EXECUTE_HANDLER) { return "?"; }
}

ClassDesc* DescByName(const char* name, ClassDesc** cache) {
  if (!*cache) {
    uint32_t c = 0xFFFFFFFFu;
    for (const char* s = name; *s; s++) {
      c ^= (uint8_t)*s;
      for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
    }
    *cache = FindClass(~c);
  }
  return *cache;
}

typedef void*(__thiscall* GetComponentFn)(void* entity, ClassDesc* desc);
void* ArenaOf(void* entity) {
  static ClassDesc* d;
  if (!entity || !DescByName("DuelArenaComponent", &d)) return nullptr;
  return ((GetComponentFn)Sym("Entity_GetComponent"))(entity, d);
}

void* NPCSpawnerOf(void* entity) {
  static ClassDesc* d;
  if (!entity || !DescByName("NPCSpawner", &d)) return nullptr;
  return ((GetComponentFn)Sym("Entity_GetComponent"))(entity, d);
}

bool g_duelLog;  // UNSEALED_TEST_DUELLOG
void LogSpawner(const char* tag, uint8_t* sp);

void LogMgr(const char* tag) {
  uint8_t* m = DuelMgr();
  if (!m) {
    Log("duel %s: no manager", tag);
    return;
  }
  void* arena = SlotObj(m + 0x764);
  void* ent = SlotObj(m + 0x760);
  void* enemy = SlotObj(m + 0x2a0);
  Log("duel %s: state=%d arenaEnt=%08x arena=%p enemy=%p(%s %08x)", tag, *(int*)(m + 0x34), ObjId(ent), arena, enemy, ClassOf(enemy),
      ObjId(enemy));
}

// ---- diagnostics hooks ----
typedef void(__thiscall* ArenaEventFn)(uint8_t* mgr, uint8_t* ev);
ArenaEventFn g_arenaEvent;
void __fastcall ArenaEventHook(uint8_t* mgr, void*, uint8_t* ev) {
  void* ent = ev ? SlotObj(ev + 0x14) : nullptr;
  Log("duel: DuelArenaEvent type %d entity %08x", ev ? *(int*)(ev + 0x10) : -1, ObjId(ent));
  LogMgr("before");
  g_arenaEvent(mgr, ev);
  LogMgr("after");
}

typedef void(__thiscall* GenericSpawnFn)(uint8_t* mgr, void* entity, float f);
GenericSpawnFn g_genericSpawn;
void __fastcall GenericSpawnHook(uint8_t* mgr, void*, void* entity, float f) {
  Log("duel: GenericEnemySpawn entity %08x %.2f", ObjId(entity), f);
  LogMgr("before");
  g_genericSpawn(mgr, entity, f);
  LogMgr("after");
}

typedef uint8_t(__thiscall* GetEnemyFn)(uint8_t* mgr, uint8_t* arena, void* out);
GetEnemyFn g_getEnemy;
bool Flag(int i, const void* arena);
uint8_t __fastcall GetEnemyHook(uint8_t* mgr, void*, uint8_t* arena, void* out) {
  // TU DuelArena activation (82730F88) skips the "enemy present" check in DLC worlds when the arena's
  // EnemySpawnEvent had f[0] set (the enemy was only just requested from its spawner).
  uintptr_t ret = (uintptr_t)_ReturnAddress(), act = (uintptr_t)Sym("DuelMgr_ActivateArena");
  if (ret > act && ret < act + 0x200 && Flag(0, arena)) {
    Log("duel: arena activation: enemy check skipped (EnemySpawnEvent f0)");
    return 1;
  }
  uint8_t r = g_getEnemy(mgr, arena, out);
  // +0x3c is the spawner's Entity, not its NPCSpawner component (reading +0x5c of the Entity crashed).
  void* spEntity = arena ? SlotObj(arena + 0x3c) : nullptr;
  auto* sp = (uint8_t*)NPCSpawnerOf(spEntity);
  Log("duel: GetArenaEnemy arena %p -> %d (spawner entity %08x, NPCSpawner %p, npc %p) ret=%08x", arena, r, ObjId(spEntity), sp,
      sp ? SlotObj(sp + 0x5c) : nullptr, (unsigned)ret);
  return r;
}

typedef void(__thiscall* VoidFn)(void* self);
VoidFn g_stop, g_requestSpawn, g_reset;
int g_stopLog;
void __fastcall StopHook(void* mgr, void*) {
  if (++g_stopLog <= 50) Log("duel: Stop (state %d) ret=%08x", *(int*)((uint8_t*)mgr + 0x34), (unsigned)(uintptr_t)_ReturnAddress());
  g_stop(mgr);
  DuelForgetArena();  // TU 82730790 clears the flags
}

constexpr int kMaxSpawners = 64;
// Diagnostics: spawners that were asked for an NPC. Their level section can unload at any time, so a spawner is looked up
// again through its entity's id before each read (reading a freed one crashed after the Water Tank fights).
struct Tracked {
  uint32_t entity;
  uint8_t* sp;
  uint32_t count;
  void* npc;
};
Tracked g_spawners[kMaxSpawners];
int g_spawnerCount;
bool g_trackAll;  // UNSEALED_TEST_TRACKALL: track every spawner, to test unloading without a fight
void Track(uint8_t* sp) {
  for (int i = 0; i < g_spawnerCount; i++)
    if (g_spawners[i].sp == sp) return;
  void* ent = *(void**)(sp + 8);
  uint32_t entity = ObjId(ent);
  if (entity && NPCSpawnerOf(ent) == sp && g_spawnerCount < kMaxSpawners)
    g_spawners[g_spawnerCount++] = {entity, sp, *(uint32_t*)(sp + 0x58), SlotObj(sp + 0x5c)};
}

void __fastcall RequestSpawnHook(uint8_t* sp, void*) {
  Log("duel: NPCSpawner %08x RequestSpawn (count %u, npc %p) ret=%08x", ObjId(sp), *(uint32_t*)(sp + 0x58), SlotObj(sp + 0x5c),
      (unsigned)(uintptr_t)_ReturnAddress());
  Track(sp);
  g_requestSpawn(sp);
}
void __fastcall ResetHook(uint8_t* sp, void*) {
  // Loading an area resets its spawners too, before they have an NPC.
  if (void* npc = SlotObj(sp + 0x5c))
    Log("duel: NPCSpawner of %08x reset, npc %p ret=%08x", ObjId(*(void**)(sp + 8)), npc, (unsigned)(uintptr_t)_ReturnAddress());
  if (g_duelLog) LogSpawner("reset", sp);
  g_reset(sp);
}

// ---- TU EnemySpawnEventSeed / EnemySpawnEvent ----
// Wrapped body of the seed (EventSeed::Serialize: link tag + inline event): u8 tag, then the event as
// objId, classId, u32 len, blob = EntityEvent fields (12 bytes), u32 arena entity id, u8 flags[6].
struct SpawnEvent {
  uint32_t entity;
  uint8_t f[6];
};
bool ParseSpawnSeed(void* seed, SpawnEvent* out) {
  uint32_t len;
  const uint8_t* b = DlcOpaqueBlob(seed, &len);
  if (!b || len < 1 + 12 + 12 + 10 || b[0] != 0) return false;
  uint32_t evLen;
  memcpy(&evLen, b + 9, 4);
  if (evLen < 22 || 13 + evLen > len) return false;
  memcpy(&out->entity, b + 13 + 12, 4);
  memcpy(out->f, b + 13 + 16, 6);
  return true;
}

typedef void*(__thiscall* ObjFindFn)(void* objMgr, uint32_t id);
void* ObjById(uint32_t id) {
  void* om = *(void**)Sym("g_ObjectManagerPtr");
  return om && id ? ((ObjFindFn)Sym("ObjMgrFind"))(om, id) : nullptr;
}

// slot = handle field; takes a reference on obj's handle and drops the old one (engine 0x5CE260 pattern)
typedef void*(__thiscall* HandleOfFn)(void* registry, void* obj);
void SetHandle(uint8_t* slot, void* obj) {
  void* h = ((HandleOfFn)Sym("LoadedObj_HandleOf"))((void*)Sym("g_LoadedObjRegistry"), obj);
  void* old = *(void**)slot;
  *(void**)slot = h;
  ((VoidFn)Sym("Handle_Release"))(&old);
}

// TU duel manager fields 0xba3..0xba8 (EnemySpawnEvent flags) do not exist on PC; kept here with the arena
// they were set for. f[0]: spawn the arena's enemy now (and skip the "enemy present" check when the arena
// is activated), f[1]: register the arena's NPC as the enemy when it spawns while the fight is running,
// f[3], f[5]: see struggle.cpp and duelevents.cpp, f[2], f[4]: see clash.cpp.
uint8_t* g_flagArena;
uint8_t g_flags[6];
bool Flag(int i, const void* arena) { return arena && EpilogueActive() && arena == g_flagArena && g_flags[i]; }

typedef void*(__thiscall* SlotFn)(void* self);
// Port of TU DuelManager::OnEnemySpawnEvent (82731470).
void EnemySpawn(const SpawnEvent& ev) {
  uint8_t* m = DuelMgr();
  if (!m) return;
  void* entity = ObjById(ev.entity);
  auto* arena = (uint8_t*)ArenaOf(entity);
  if (!arena || arena[0xc] != 0xff) {
    Log("duel: EnemySpawnEvent: arena entity %08x not ready (entity %p arena %p)", ev.entity, entity, arena);
    return;
  }
  void* cur = SlotObj(m + 0x764);
  if (cur && cur != arena) {
    ((VoidFn)Sym("DuelMgr_PreStop"))(m);
    ((VoidFn)Sym("DuelMgr_Stop"))(m);
  }
  if (*(int*)(m + 0x34) != 1 || !arena[0x52]) {
    Log("duel: EnemySpawnEvent ignored (state %d, arena enabled %d)", *(int*)(m + 0x34), arena[0x52]);
    return;
  }
  SetHandle(m + 0x760, entity);
  SetHandle(m + 0x764, arena);
  g_flagArena = arena;
  memcpy(g_flags, ev.f, 6);
  if (!ev.f[0]) return;
  void* spEntity = SlotObj((uint8_t*)((SlotFn)Sym("DuelArena_CurrentSpawner"))(arena));
  auto* sp = (uint8_t*)NPCSpawnerOf(spEntity);
  if (!sp) {
    Log("duel: EnemySpawnEvent: arena has no spawner");
    return;
  }
  if (!SlotObj(sp + 0x5c)) {
    ((VoidFn)Sym("NPCSpawner_RequestSpawn"))(sp);
    return;
  }
  if (!SlotObj(m + 0x40) || !((GetEnemyFn)Sym("DuelMgr_GetArenaEnemy"))(m, arena, m + 0x2a0)) {
    ((VoidFn)Sym("DuelMgr_Stop"))(m);
    return;
  }
  // NPC already there: the fight goes on (TU state 3). TU respawns a dead NPC here (Reset + RequestSpawn); not ported.
  *(int*)(m + 0x34) = 3;
}

void __fastcall SpawnSeedFire(void* seed, void*, uint32_t, uint32_t, uint32_t) {
  SpawnEvent ev;
  if (!ParseSpawnSeed(seed, &ev)) {
    Log("duel: EnemySpawnEventSeed %08x: bad blob", ObjId(seed));
    return;
  }
  Log("duel: EnemySpawnEvent seed %08x arena entity %08x flags %u %u %u %u %u %u", ObjId(seed), ev.entity, ev.f[0], ev.f[1], ev.f[2],
      ev.f[3], ev.f[4], ev.f[5]);
  LogMgr("before");
  EnemySpawn(ev);
  LogMgr("after");
}

// PC 0x816A40 (TU 82730DC0): a spawner reports its NPC. TU also accepts it in state 4 (arena running) when
// the arena's EnemySpawnEvent had f[1] set, which registers the NPC as the duel enemy.
typedef void(__thiscall* NpcSpawnedFn)(uint8_t* mgr, void* ev);
NpcSpawnedFn g_npcSpawned;
void __fastcall NpcSpawnedHook(uint8_t* mgr, void*, void* ev) {
  int st = *(int*)(mgr + 0x34);
  bool tu = st == 4 && Flag(1, SlotObj(mgr + 0x764));
  bool shift = st == 0 && ShapeShiftSpawning();  // TU: also while the fight is running, and that state stays
  Log("duel: NPC spawned event (state %d%s%s)", st, tu ? ", EnemySpawnEvent f1" : "", shift ? ", shape-shift" : "");
  if (tu || shift) *(int*)(mgr + 0x34) = 1;
  g_npcSpawned(mgr, ev);
  if (shift && (*(int*)(mgr + 0x34) == 1 || *(int*)(mgr + 0x34) == 3)) {
    *(int*)(mgr + 0x34) = 0;
    if (void* npc = SlotObj(mgr + 0x2a0))
      ((void(__thiscall*)(void*, void*, int))Sym("DuelMgr_SetSidekickOut"))(mgr, npc, 1);  // waits for the end of the shape-shift
  }
  if (tu && *(int*)(mgr + 0x34) == 3) *(int*)(mgr + 0x34) = 4;
  LogMgr("after");
}

// ---- Test only: UNSEALED_TEST_SPEED=N runs the game clock N times faster while there is no fight and no cutscene ----
typedef BOOL(WINAPI* QpcFn)(LARGE_INTEGER*);
QpcFn g_qpc;
int g_speedMax, g_speed = 1, g_speedSecs;  // UNSEALED_TEST_SPEEDSECS=N: only for the first N seconds
CRITICAL_SECTION g_qpcLock;
LONGLONG g_qpcReal, g_qpcScaled;
BOOL WINAPI QpcHook(LARGE_INTEGER* out) {
  LARGE_INTEGER now;
  BOOL r = g_qpc(&now);
  EnterCriticalSection(&g_qpcLock);
  if (!g_qpcReal) g_qpcReal = g_qpcScaled = now.QuadPart;
  if (now.QuadPart > g_qpcReal) {
    g_qpcScaled += (now.QuadPart - g_qpcReal) * g_speed;
    g_qpcReal = now.QuadPart;
  }
  out->QuadPart = g_qpcScaled;
  LeaveCriticalSection(&g_qpcLock);
  return r;
}
void SpeedInit() {
  char v[16];
  uint32_t n = GetEnvironmentVariableA("UNSEALED_TEST_SPEED", v, sizeof v);
  if (!n || n >= sizeof v || (g_speedMax = atoi(v)) < 2) {
    g_speedMax = 0;
    return;
  }
  if (GetEnvironmentVariableA("UNSEALED_TEST_SPEEDSECS", v, sizeof v)) g_speedSecs = atoi(v);
  InitializeCriticalSection(&g_qpcLock);
  g_qpc = QueryPerformanceCounter;
  Log("test: UNSEALED_TEST_SPEED=%d %s", g_speedMax,
      HookIat("KERNEL32.dll", "QueryPerformanceCounter", (void*)&QpcHook, nullptr) ? "ok" : "FAILED");
}
}  // namespace
unsigned long long TestClock() {
  if (!g_speedMax) return GetTickCount64();
  LARGE_INTEGER t, f;
  QpcHook(&t);
  QueryPerformanceFrequency(&f);
  return t.QuadPart * 1000 / f.QuadPart;
}
namespace {

// ---- Test only: UNSEALED_TEST_TELEPORT="seconds:x,y,z[;seconds:x,y,z..]" moves the Prince there that long after he first exists ----
// A stop written "seconds:@ENTITYID" goes to that entity's position (lifted 1 m), looked up when the stop is due; "seconds:!ENTITYID" starts that
// entity's scene instead. "+seconds" counts from the stop before it, or from the end of the last cutscene if that is later; the first one after New
// Game waits for the opening.
struct {
  int n, next;
  bool after[8], scene[8];
  ULONGLONG last;
  float t[8], pos[8][3];
  uint32_t ent[8];
  ULONGLONG t0;
} g_tele;
void TeleportInit() {
  char v[256];
  uint32_t n = GetEnvironmentVariableA("UNSEALED_TEST_TELEPORT", v, sizeof v);
  if (!n || n >= sizeof v) return;
  for (const char* p = v; p && g_tele.n < 8; p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr) {
    float* q = g_tele.pos[g_tele.n];
    g_tele.after[g_tele.n] = *p == '+';
    char kind;
    if (sscanf(p, "%f:%c%x", &g_tele.t[g_tele.n], &kind, &g_tele.ent[g_tele.n]) == 3 && (kind == '@' || kind == '!')) {
      g_tele.scene[g_tele.n] = kind == '!';
      g_tele.n++;
      continue;
    }
    g_tele.ent[g_tele.n] = 0;
    if (sscanf(p, "%f:%f,%f,%f", &g_tele.t[g_tele.n], &q[0], &q[1], &q[2]) != 4) break;
    g_tele.n++;
  }
  Log("test: UNSEALED_TEST_TELEPORT=%s (%d stops)", v, g_tele.n);
}
}  // namespace
void* MoveEntity(void* e, const float* p) {
  typedef void(__thiscall * SetPosFn)(void*, const float*);
  void* phys = ((SlotFn)Sym("Entity_GetPhysComp"))(e);  // same two calls as SetPosClip (0x7C4370), mode 2
  if (phys) ((SetPosFn)Sym("PhysComp_SetPosition"))(phys, p);
  ((SetPosFn)Sym("Entity_SetPosition"))(e, p);
  return phys;
}
namespace {
void TeleportTick() {
  if (!g_tele.n && !g_speedMax) return;
  uint8_t* m = DuelMgr();
  auto* prince = m ? (uint8_t*)SlotObj(m + 0x40) : nullptr;
  // New Game: only once the King's arena is there. With a save loaded through the menu any area will do.
  static const bool anyArea = GetEnvironmentVariableA("UNSEALED_MANUAL_MENU", nullptr, 0) != 0;
  if (!prince || !(anyArea || ObjById(0x6529c01e))) return;
  if (!g_tele.t0) {
    g_tele.t0 = GetTickCount64();
    Log("test: Prince %p at %.2f %.2f %.2f", prince, *(float*)(prince + 0x40), *(float*)(prince + 0x44), *(float*)(prince + 0x48));
  }
  ULONGLONG ms = GetTickCount64() - g_tele.t0;
  if (g_speedMax) {  // fights, the enemy's arrival, and scenes are tested at normal speed
    int state = *(int*)(m + 0x34);
    bool calm = (state == 1 || state == 2) && GetTickCount64() - CutsceneLastPlayed() > 500;
    g_speed = calm && !(g_speedSecs && ms > g_speedSecs * 1000ull) ? g_speedMax : 1;
  }
  static ULONGLONG lastLog;
  if (ms - lastLog > 1000) {
    lastLog = ms;
    Log("test: %.1fs Prince at %.2f %.2f %.2f", ms / 1000.0, *(float*)(prince + 0x40), *(float*)(prince + 0x44), *(float*)(prince + 0x48));
  }
  if (g_tele.next >= g_tele.n) return;
  ULONGLONG from = g_tele.t0, now = GetTickCount64();
  if (g_tele.after[g_tele.next]) {
    ULONGLONG scene = CutsceneLastPlayed();
    if (!g_tele.next && !anyArea && !scene) return;
    from = g_tele.last > from ? g_tele.last : from;
    from = scene > from ? scene : from;
  }
  if (now < from + (ULONGLONG)(g_tele.t[g_tele.next] * 1000)) return;
  g_tele.last = now;
  if (g_tele.scene[g_tele.next]) {
    CutsceneTestStart(g_tele.ent[g_tele.next++]);
    return;
  }
  float* q = g_tele.pos[g_tele.next];
  if (uint32_t id = g_tele.ent[g_tele.next]) {
    auto* e = (uint8_t*)ObjById(id);
    if (!e) {
      Log("test: teleport target %08x not loaded", id);
      g_tele.next++;
      return;
    }
    q[0] = *(float*)(e + 0x40);
    q[1] = *(float*)(e + 0x44);
    q[2] = *(float*)(e + 0x48) + 1;
  }
  g_tele.next++;
  alignas(16) float p[4] = {q[0], q[1], q[2], 1.0f};
  void* phys = MoveEntity(prince, p);
  Log("test: teleported Prince (phys %p) to %.2f %.2f %.2f", phys, p[0], p[1], p[2]);
}

// Spawner tick list (world +0x74 -> +8): a spawner spawns from its tick (0x944840) while enabled (+0xc == 0xff) and
// pending (+0x55 & 2), automatically when +0x54 & 1, else on request (+0x58). Logged with UNSEALED_TEST_DUELLOG only: loading
// an area adds dozens of spawners.
struct SpawnerState {
  uint8_t en, d, f54, f55;
  uint32_t req;
  void* npc;
};
std::map<uint8_t*, SpawnerState> g_spState;
void LogSpawner(const char* tag, uint8_t* sp) {
  SpawnerState n = {sp[0xc],           sp[0xd], (uint8_t)(sp[0x54] & 1), (uint8_t)(sp[0x55] & 2), *(uint32_t*)(sp + 0x58),
                    SlotObj(sp + 0x5c)};  // other bits are junk
  auto it = g_spState.find(sp);
  bool same = it != g_spState.end() && !memcmp(&it->second.en, &n.en, 4) && it->second.req == n.req && it->second.npc == n.npc;
  g_spState[sp] = n;
  if (same && tag[0] == 't') return;
  Log("spawner %s: entity %08x (%p) enabled %02x d %02x auto %u pending %u req %u npc %p", tag, ObjId(*(void**)(sp + 8)), sp, n.en, n.d,
      n.f54, n.f55 >> 1, n.req, n.npc);
}
VoidFn g_spTick;
void __fastcall SpawnerTickHook(uint8_t* sp, void*) {
  if (g_duelLog) LogSpawner("tick", sp);
  if (g_trackAll) Track(sp);
  g_spTick(sp);
}
typedef void(__thiscall* ListAddFn)(void* list, uint8_t* sp);
ListAddFn g_listAdd;
void __fastcall SpawnerListAddHook(void* list, void*, uint8_t* sp) {
  LogSpawner("list add", sp);
  g_listAdd(list, sp);
}

int g_tick;
int g_lastState = -99;
void* g_lastArena;

// Test only (UNSEALED_TEST_DUELLOG): enemy health and distance, when they change. DuelActor = mgr+0x2a0 (enemy), +0x40 (Prince);
// actor+0x254 = health interface (vtbl+0x14: u8 health, see EnemyLifeCondition 0x7EBA10).
bool g_testElikaUp;  // UNSEALED_TEST_ELIKAUP: Elika does not start the duel knocked down
int g_testDamage;    // UNSEALED_TEST_DAMAGE=N: enemy damage times N
// The enemy's health interface: vtbl+8 = current, +0xc = set, +0x10 = max, +0x20 = subtract.
typedef void(__thiscall* HpFn)(void* hp, int v);
HpFn g_hpSet, g_hpSub;
int HpGet(void* hp, int slot) { return ((int(__thiscall*)(void*))(*(void***)hp)[slot])(hp); }
void HpLog(const char* what, void* hp, int v, uint32_t* sp) {
  char buf[200] = "";
  int n = 0, k = 0;
  Section text = ExeSection(".text");
  for (int i = 0; i < 300 && k < 9 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
    if (sp[i] >= text.start && sp[i] < text.end) {
      n += sprintf(buf + n, " %x", sp[i]);
      k++;
    }
  Log("test: hp %d %s %d stack:%s", HpGet(hp, 2), what, v, buf);
}
void __fastcall HpSetHook(void* hp, void*, int v) {
  HpLog("set", hp, v, (uint32_t*)&v - 1);
  int cur = HpGet(hp, 2);
  if (g_testDamage && v < cur) v = cur - (cur - v) * g_testDamage;
  g_hpSet(hp, v < 0 ? 0 : v);
}
void __fastcall HpSubHook(void* hp, void*, int v) {
  HpLog("sub", hp, v, (uint32_t*)&v - 1);
  g_hpSub(hp, g_testDamage ? v * g_testDamage : v);
}
// Data breakpoint (DR0, write) on the enemy's current health: logs who changes it.
uint32_t* g_hpWatch;
LONG CALLBACK HpWatchVeh(EXCEPTION_POINTERS* x) {
  if (x->ExceptionRecord->ExceptionCode != EXCEPTION_SINGLE_STEP || !(x->ContextRecord->Dr6 & 1)) return EXCEPTION_CONTINUE_SEARCH;
  x->ContextRecord->Dr6 = 0;
  static uint32_t last;
  if (*g_hpWatch == last) return EXCEPTION_CONTINUE_EXECUTION;
  char buf[200] = "";
  int n = 0, k = 0;
  Section text = ExeSection(".text");
  auto* sp = (uint32_t*)x->ContextRecord->Esp;
  for (int i = 0; i < 600 && k < 14 && !IsBadReadPtr(&sp[i], 4); i++)
    if (sp[i] >= text.start && sp[i] < text.end) {
      n += sprintf(buf + n, " %x", sp[i]);
      k++;
    }
  Log("test: hp now %u eip=%08x stack:%s", *g_hpWatch, x->ContextRecord->Eip, buf);
  last = *g_hpWatch;
  return EXCEPTION_CONTINUE_EXECUTION;
}
DWORD WINAPI HpWatchThread(void*) {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
  THREADENTRY32 te = {sizeof te};
  int n = 0;
  for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
    if (te.th32OwnerProcessID != GetCurrentProcessId() || te.th32ThreadID == GetCurrentThreadId()) continue;
    HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
    if (!th) continue;
    CONTEXT c = {};
    c.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    SuspendThread(th);
    if (GetThreadContext(th, &c)) {
      c.Dr0 = (DWORD)(uintptr_t)g_hpWatch;
      c.Dr7 = (c.Dr7 & ~0xf0003u) | 1 | (0xd << 16);  // DR0 local, write, 4 bytes
      if (SetThreadContext(th, &c)) n++;
    }
    ResumeThread(th);
    CloseHandle(th);
  }
  CloseHandle(snap);
  Log("test: health watch on %p, %d threads", g_hpWatch, n);
  return 0;
}
void HpWatch(void* entity) {
  void* bhv = ((SlotFn)Sym("Entity_GetBehavior"))(entity);
  auto* data = bhv ? ((uint8_t*(__thiscall*)(void*))(*(void***)bhv)[0xf0 / 4])(bhv) : nullptr;
  if (!data) return;
  g_hpWatch = (uint32_t*)(data + 0x50);
  AddVectoredExceptionHandler(1, HpWatchVeh);
  CloseHandle(CreateThread(nullptr, 0, HpWatchThread, nullptr, 0, nullptr));
}
// Every DuelEvent sent (type = DuelEventType at +0x14) and every change of the enemy's attitude (DuelNpcAttitude).
typedef void(__thiscall* SendEventFn)(void* ev, void* target);
SendEventFn g_sendEvent;
typedef void(__thiscall* SetAttitudeFn)(uint8_t* goal, int attitude);
SetAttitudeFn g_setAttitude;
void __fastcall SendEventHook(uint8_t* ev, void*, void* target) {
  uint8_t* m = DuelMgr();
  if (m && ev && target && !strcmp(ClassOf(ev), "DuelEvent")) {
    int t = *(int*)(ev + 0x14);
    // The Prince's current attack, as 0x7E85D0 gets it: +0x18 = id, +0x1c = stance, +0x34 = DuelDamageType (7, 8 = Elika's).
    auto* st = *(void**)(m + 0x40 + 0x250);
    auto* atk = st ? ((uint8_t*(__thiscall*)(void*))(*(void***)st)[5])(st) : nullptr;
    if (st && !atk) atk = ((uint8_t*(__thiscall*)(void*))(*(void***)st)[6])(st);
    Log("test: duel event %d (%g, %d) -> %s, Prince attack %08x stance %d damage type %d", t, *(float*)(ev + 0x18), *(int*)(ev + 0x1c),
        target == SlotObj(m + 0x2a0)  ? "enemy"
        : target == SlotObj(m + 0x40) ? "Prince"
                                      : ClassOf(target),
        atk ? *(uint32_t*)(atk + 0x18) : 0, atk ? *(int*)(atk + 0x1c) : 0, atk ? *(int*)(atk + 0x34) : 0);
    if (t == 1 || t == 40 || t == 48 || t == 52) {
      char buf[200] = "";
      int n = 0, k = 0;
      Section text = ExeSection(".text");
      auto* sp = (uint32_t*)&target;
      for (int i = 0; i < 400 && k < 12 && (uintptr_t)&sp[i + 1] <= __readfsdword(4); i++)
        if (sp[i] >= text.start && sp[i] < text.end) {
          n += sprintf(buf + n, " %x", sp[i]);
          k++;
        }
      Log("test:   sender stack%s", buf);
    }
  }
  g_sendEvent(ev, target);
}
void __fastcall SetAttitudeHook(uint8_t* goal, void*, int a) {
  Log("test: attitude %d -> %d, damage factor %g", *(int*)(goal + 0x62c), a, *(float*)(goal + 0x75c));
  g_setAttitude(goal, a);
}
void DuelLogTick() {
  uint8_t* m = DuelMgr();
  if (!m || *(int*)(m + 0x34) != 0) return;
  static int last = -1;
  static ULONGLONG lastT;
  auto* hp = *(void***)(m + 0x2a0 + 0x254);
  auto* e = (uint8_t*)SlotObj(m + 0x2a0);
  auto* p = (uint8_t*)SlotObj(m + 0x40);
  if (!hp || !e || !p) return;
  if (!g_hpSet) {
    void** vt = *(void***)hp;
    g_hpSet = (HpFn)vt[3];
    g_hpSub = (HpFn)vt[8];
    void *a = (void*)&HpSetHook, *b = (void*)&HpSubHook;
    WriteMem((uintptr_t)&vt[3], &a, 4);
    WriteMem((uintptr_t)&vt[8], &b, 4);
    HpWatch(e);
    Log("test: enemy health %d of %d", HpGet(hp, 2), HpGet(hp, 4));
  }
  int h = ((uint8_t(__thiscall*)(void*))(*(void***)hp)[5])(hp);
  ULONGLONG t = GetTickCount64();
  if (h == last && t - lastT < 2000) return;
  float dx = *(float*)(e + 0x40) - *(float*)(p + 0x40), dy = *(float*)(e + 0x44) - *(float*)(p + 0x44);
  Log("test: enemy health %d%% %d/%d (%p vt %p) pos %.1f %.1f dist2 %.1f", h, HpGet(hp, 2), HpGet(hp, 4), hp, *hp, *(float*)(e + 0x40),
      *(float*)(e + 0x44), dx * dx + dy * dy);
  last = h;
  lastT = t;
}

// Test only: UNSEALED_TEST_GOTOELIKA=seconds: that long after the duel starts, move the Prince 1 m from Elika (mgr+0x500), once.
float g_gotoElika;
void GotoElikaTick() {
  static ULONGLONG t0;
  uint8_t* m = DuelMgr();
  if (g_gotoElika <= 0 || !m || *(int*)(m + 0x34) != 0) return;
  if (!t0) t0 = GetTickCount64();
  if (GetTickCount64() - t0 < g_gotoElika * 1000) return;
  auto *e = (uint8_t*)SlotObj(m + 0x500), *p = (uint8_t*)SlotObj(m + 0x40);
  if (!e || !p) return;
  g_gotoElika = 0;
  auto *a = (float*)(e + 0x40), *b = (float*)(p + 0x40);
  Log("test: Elika at %.1f %.1f %.1f, Prince at %.1f %.1f %.1f: moving him to her", a[0], a[1], a[2], b[0], b[1], b[2]);
  alignas(16) float q[4] = {a[0] + 1, a[1], a[2] + 0.1f, 1};
  MoveEntity(p, q);
}

// Test only: UNSEALED_TEST_LEDGE="x0,y,step,seconds,x1[,dx[,dy]]": from 2 s after the duel starts, put the enemy at x0,y and the Prince at
// x0+dx,y+dy (default -2, 0), then step further every `seconds` until x1 or until a struggle starts (to find and test the King's ledge).
// More arenas: separate their settings with ';' (used in order, each from the start of that arena's fight).
struct {
  float x, y, step, secs, x1, dx, dy;
  ULONGLONG next;
  bool on;
} g_ledge;
char g_ledgeCfg[200];
int g_ledgeArena;
bool LedgeNext() {
  char* p = g_ledgeCfg;
  for (int i = 0; i < g_ledgeArena && p; i++) p = strchr(p, ';') ? strchr(p, ';') + 1 : nullptr;
  g_ledgeArena++;
  g_ledge = {};
  g_ledge.dx = -2;
  return p && sscanf(p, "%f,%f,%f,%f,%f,%f,%f", &g_ledge.x, &g_ledge.y, &g_ledge.step, &g_ledge.secs, &g_ledge.x1, &g_ledge.dx,
                     &g_ledge.dy) >= 5;
}
void LedgeTick() {
  static void* arena;
  uint8_t* m = DuelMgr();
  if (g_ledgeCfg[0] && m && *(int*)(m + 0x34) == 0 && SlotObj(m + 0x764) != arena) {
    arena = SlotObj(m + 0x764);
    StruggleSeen(true);
    g_ledge.on = LedgeNext();
    void* elika = SlotObj(m + 0x500);
    Log("test: arena %d, Elika %p", g_ledgeArena, elika);
  }
  if (!g_ledge.on || !m || *(int*)(m + 0x34) != 0) return;
  ULONGLONG t = GetTickCount64();
  if (!g_ledge.next) g_ledge.next = t + 2000;
  if (t < g_ledge.next || !ClashTestReady()) return;
  auto *e = (uint8_t*)SlotObj(m + 0x2a0), *p = (uint8_t*)SlotObj(m + 0x40);
  if (!e || !p) return;
  if (g_ledge.x > g_ledge.x1) g_ledge.on = false;
  if (StruggleSeen(false)) g_ledge.on = false;  // else the next step moves him away in the frame in which he loses, and the arena goes on
  if (!g_ledge.on) return;
  float ez = *(float*)(e + 0x48), pz = *(float*)(p + 0x48);
  Log("test: ledge step: enemy %.1f %.1f %.1f, Prince %.1f %.1f %.1f -> enemy x %.1f", *(float*)(e + 0x40), *(float*)(e + 0x44), ez,
      *(float*)(p + 0x40), *(float*)(p + 0x44), pz, g_ledge.x);
  alignas(16) float a[4] = {g_ledge.x, g_ledge.y, pz + 0.1f, 1}, b[4] = {g_ledge.x + g_ledge.dx, g_ledge.y + g_ledge.dy, pz + 0.1f, 1};
  MoveEntity(e, a);
  MoveEntity(p, b);
  g_ledge.x += g_ledge.step;
  g_ledge.next = t + (ULONGLONG)(g_ledge.secs * 1000);
}

}  // namespace

bool DuelEventFlag(int i) {
  uint8_t* m = DuelMgr();
  return m && Flag(i, SlotObj(m + 0x764));
}
void* DuelObjById(uint32_t id) { return ObjById(id); }
uint32_t DuelObjId(const void* obj) { return ObjId(obj); }

// TU 82704C08.
bool DuelDropEnemy() {
  uint8_t* m = DuelMgr();
  auto* arena = m && *(int*)(m + 0x34) == 0 ? (uint8_t*)SlotObj(m + 0x764) : nullptr;
  auto* sp = arena ? (uint8_t*)NPCSpawnerOf(SlotObj((uint8_t*)((SlotFn)Sym("DuelArena_CurrentSpawner"))(arena))) : nullptr;
  if (!sp) {
    Log("duel: no spawner to take the enemy back");
    return false;
  }
  uint8_t* actor = m + 0x2a0;
  ((VoidFn)Sym("NPCSpawner_Reset"))(sp);
  fighters::SetState(actor, 0x98);
  uint8_t
      arenaFlags[3];  // set by the arena for this slot (+0x25b = plays his entrance); the TU has a second clear function that keeps them
  memcpy(arenaFlags, actor + 0x25b, 3);
  ((VoidFn)Sym("DuelActor_Clear"))(actor);
  memcpy(actor + 0x25b, arenaFlags, 3);
  ((VoidFn)Sym("Handle_Clear"))(actor);
  return true;
}
// TU 82731950 and 827033D8: the spawners of the arena take turns (the PC's own DuelArena_SelectSpawner picks one at random).
void DuelNextEnemy() {
  uint8_t* m = DuelMgr();
  auto* arena = m && *(int*)(m + 0x34) == 0 ? (uint8_t*)SlotObj(m + 0x764) : nullptr;
  if (!arena) return;
  void** list = *(void***)(arena + 0x18);
  int n = *(int*)(arena + 0x1c) & 0x3fff, at = 0;
  for (int i = 0; i < n; i++)
    if (list[i] == *(void**)(arena + 0x3c)) at = i;
  for (int i = 1; i <= n; i++) {
    void* next = HObj(list[(at + i) % n]);
    if (!next || !NPCSpawnerOf(next)) continue;
    SetHandle(arena + 0x3c, next);
    break;
  }
  arena[0x51] = 1;
  arena[0x53] = 0;  // the arena has had its boss; without this DuelMgr_GetArenaEnemy refuses another one
  void* spEntity = SlotObj(arena + 0x3c);
  auto* sp = (uint8_t*)NPCSpawnerOf(spEntity);
  void* npc = sp ? SlotObj(sp + 0x5c) : nullptr;
  Log("duel: spawner %08x is next (%d in the arena, npc %p)", ObjId(spEntity), n, npc);
  if (!sp) return;
  if (npc && ((GetEnemyFn)Sym("DuelMgr_GetArenaEnemy"))(m, arena, m + 0x2a0)) return;
  if (npc) ((VoidFn)Sym("NPCSpawner_Reset"))(sp);
  sp[0x8c] = 1;  // TU 82731A44; 0x6B2390 then marks the newcomer and the parts of his behaviour when he is spawned
  ((VoidFn)Sym("NPCSpawner_RequestSpawn"))(sp);
}

void DuelTestTick() { TeleportTick(); }

// Test only: UNSEALED_TEST_HIT=ms hits the enemy that often during a fight, from wherever the Prince is, for 10, also while blows do not hurt him:
// with OneHitKill he dies of it. The two that are immune do at once what they do after a real hit with OneHitKill.
int g_testHit;
void TestHitTick() {
  static ULONGLONG next;
  uint8_t* m = DuelMgr();
  if (!g_testHit || !m) return;
  ULONGLONG now = GetTickCount64();
  if (*(int*)(m + 0x34) != 0 || fighters::Busy(m) || !fighters::Usable(fighters::Prince(m)) || !fighters::Usable(fighters::Foe(m))) {
    next = now + g_testHit;
    return;
  }
  if (now < next) return;
  next = now + g_testHit;
  if (TrainerBeatImmune(m)) return;
  uint8_t* foe = fighters::Entity(fighters::Foe(m));
  void* health = *(void**)(fighters::Foe(m) + 0x254);
  if (!health || HpGet(health, 2) <= 0) return;  // dead already
  void* behavior = ((SlotFn)Sym("Entity_GetBehavior"))(foe);
  void* part = behavior ? ((void*(__thiscall*)(void*, int))Sym("Behavior_GetPart"))(behavior, 8) : nullptr;
  void* goal = part ? ((SlotFn)(*(void***)part)[0x44 / 4])(part) : nullptr;
  if (!goal) return;
  Log("test: the enemy %08x is hit, %.1f m away", DuelObjId(foe), fighters::Dist(m));
  ((void(__thiscall*)(void*, int, int))Sym("DuelGoal_ApplyDamage"))(
      goal, 10, 3);  // what the damage handler (DuelGoal_OnDamage) ends with, if he can be hurt
}

void DuelTick() {
  SettingsTick();
  TestHitTick();
  TeleportTick();
  GotoElikaTick();
  LedgeTick();
  ShapeShiftTick();
  ClashTick();
  WallsTick();
  if (g_duelLog) DuelLogTick();
  if (g_testElikaUp && DuelMgr()) DuelMgr()[0x79e] = 0;  // "sidekick starts knocked down" (event +0x31), read by 0x82CE50
  if (++g_tick % 60) return;
  uint8_t* m = DuelMgr();
  if (!m) return;
  int st = *(int*)(m + 0x34);
  void* arena = SlotObj(m + 0x764);
  if (st != g_lastState || arena != g_lastArena) {
    g_lastState = st;
    g_lastArena = arena;
    LogMgr("tick");
  }
  for (int i = 0; i < g_spawnerCount; i++) {
    Tracked& t = g_spawners[i];
    if (NPCSpawnerOf(ObjById(t.entity)) != t.sp) {
      Log("duel: spawner of %08x unloaded", t.entity);
      g_spawners[i--] = g_spawners[--g_spawnerCount];
      continue;
    }
    uint32_t c = *(uint32_t*)(t.sp + 0x58);
    void* npc = SlotObj(t.sp + 0x5c);
    if (c != t.count || npc != t.npc) {
      Log("duel: NPCSpawner of %08x count %u -> %u, npc %p -> %p (%s %08x)", t.entity, t.count, c, t.npc, npc, ClassOf(npc), ObjId(npc));
      t.count = c;
      t.npc = npc;
    }
  }
}

void InstallDuelHooks() {
  g_duelLog = GetEnvironmentVariableA("UNSEALED_TEST_DUELLOG", nullptr, 0) != 0;
  g_testElikaUp = GetEnvironmentVariableA("UNSEALED_TEST_ELIKAUP", nullptr, 0) != 0;
  g_trackAll = GetEnvironmentVariableA("UNSEALED_TEST_TRACKALL", nullptr, 0) != 0;
  char dmg[16];
  if (GetEnvironmentVariableA("UNSEALED_TEST_GOTOELIKA", dmg, sizeof dmg)) g_gotoElika = (float)atof(dmg);
  GetEnvironmentVariableA("UNSEALED_TEST_LEDGE", g_ledgeCfg, sizeof g_ledgeCfg);
  if (g_duelLog) {
    g_sendEvent = (SendEventFn)Detour(Sym("Event_Send"), (void*)&SendEventHook, 7, nullptr);
    g_setAttitude = (SetAttitudeFn)Detour(Sym("DuelGoal_SetAttitude"), (void*)&SetAttitudeHook, 6, nullptr);
  }
  if (GetEnvironmentVariableA("UNSEALED_TEST_DAMAGE", dmg, sizeof dmg)) g_testDamage = atoi(dmg);
  if (GetEnvironmentVariableA("UNSEALED_TEST_HIT", dmg, sizeof dmg)) g_testHit = atoi(dmg);
  SpeedInit();
  TeleportInit();
  g_arenaEvent = (ArenaEventFn)Detour(Sym("DuelMgr_ArenaEvent"), (void*)&ArenaEventHook, 6, nullptr);
  g_genericSpawn = (GenericSpawnFn)Detour(Sym("DuelMgr_GenericEnemySpawn"), (void*)&GenericSpawnHook, 5, nullptr);
  g_getEnemy = (GetEnemyFn)Detour(Sym("DuelMgr_GetArenaEnemy"), (void*)&GetEnemyHook, 5, nullptr);
  g_stop = (VoidFn)Detour(Sym("DuelMgr_Stop"), (void*)&StopHook, 6, nullptr);
  g_requestSpawn = (VoidFn)Detour(Sym("NPCSpawner_RequestSpawn"), (void*)&RequestSpawnHook, 5, nullptr);
  g_reset = (VoidFn)Detour(Sym("NPCSpawner_Reset"), (void*)&ResetHook, 6, nullptr);
  g_npcSpawned = (NpcSpawnedFn)Detour(Sym("DuelMgr_OnNPCSpawned"), (void*)&NpcSpawnedHook, 10, nullptr);
  if (g_duelLog || g_trackAll) g_spTick = (VoidFn)Detour(Sym("Spawner_Tick"), (void*)&SpawnerTickHook, 6, nullptr);
  if (g_duelLog) g_listAdd = (ListAddFn)Detour(Sym("SpawnerList_Add"), (void*)&SpawnerListAddHook, 10, nullptr);
  InstallStruggleHooks();
  InstallClashHooks();
  InstallShapeShiftHooks();
  InstallWallHooks();
  OverrideDlcVirtual("EnemySpawnEventSeed", 9, (void*)&SpawnSeedFire, nullptr);
  Log("duel hooks: %s %s %s %s %s %s %s", g_arenaEvent ? "ok" : "FAIL", g_genericSpawn ? "ok" : "FAIL", g_getEnemy ? "ok" : "FAIL",
      g_stop ? "ok" : "FAIL", g_requestSpawn ? "ok" : "FAIL", g_reset ? "ok" : "FAIL", g_npcSpawned ? "ok" : "FAIL");
}

void DuelForgetArena() {
  g_flagArena = nullptr;
  ClashForgetFight();
  ShapeShiftForgetFight();
}
