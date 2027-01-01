// Energize plates of the Epilogue (the purple power plates).
//
// 1. The powers. An Energize plate is a Rebound plate (its params class derives from Rebound), which the PC engine handles, but
//    it only launches when the plate it leads to is on (0x5D4810), and that depends on the power of that plate. The world
//    starts with all powers off (PowersManager slot 14); in the title update the DLCGamePlayAddon then turns the powers 1-5
//    and all traps on. The addon is an empty stand-in on PC, so the first plate (-> PWR_Rebound_013) had no target.
//
// 2. The walls. Launching the Prince from the plate starts a timer for each EnergizeObject (a wall or platform): it appears
//    after `delay` s, gets a warning effect `lead` s before the end and disappears `duration` s after it appeared, but not
//    while the Prince or Elika is on it. TU: params slots 9/10 (0x826016F0, 0x82601760), EnergizeObject::Start 0x8262A610,
//    Update 0x8262A7B0, SendActivate 0x82626C10. The appearance effect shows the wall and makes it solid; without the effect it
//    is turned off. Not ported: the event seed lists and the objects' own effects, which all 19 plates of the DLC leave empty.
//
// Only object ids are kept between frames: areas unload at any time.
#include "world/energize.h"
#include "dlc/classes.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/routelog.h"
#include "core/patch.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <windows.h>

namespace {

void LogPowers(const char* tag, uint8_t* mgr) {
  auto** arr = *(uint8_t***)(mgr + 0x10);
  uint32_t n = *(uint32_t*)(mgr + 0x14) & 0x3fff;
  char buf[160] = "";
  int k = 0;
  for (uint32_t i = 0; i < n && i < 12; i++) k += sprintf(buf + k, " %u:%s", *(uint32_t*)(arr[i] + 4), arr[i][0x18] ? "on" : "off");
  Log("energize: %s: powers%s", tag, buf);
}

typedef void*(__thiscall* ObjFindFn)(void* objMgr, uint32_t id);
void* ObjById(uint32_t id) {
  void* om = *(void**)Sym("g_ObjectManagerPtr");
  return om && id ? ((ObjFindFn)Sym("ObjMgrFind"))(om, id) : nullptr;
}
void* HObj(const void* h) {
  auto* p = (const uint32_t*)h;
  return p && (p[2] & 0x10000000) ? (void*)p[0] : nullptr;
}
uint32_t ObjId(const void* obj) {  // obj+4 = packed handle index, see 0x513AD0
  uint32_t v = obj ? (((const uint32_t*)obj)[1] & 0xe3ffffff) - 1 : 0xffffffff;
  if (v == 0xffffffff) return 0;
  auto* tab = *(uint8_t***)((uint8_t*)Sym("g_LoadedObjRegistry") + 0x70);
  auto* h = (uint32_t*)(tab[(v >> 14) * 3] + (v & 0x3fff) * 16);
  return h[0] == (uint32_t)(uintptr_t)obj ? h[3] : 0;
}

// TU 0x8268D9F8, slot 14 (start) of the DLCGamePlayAddon: the Epilogue starts with the powers 1-5 and all traps on. Nothing on
// PC calls the addon's slots, so the tick does this when it finds one of those powers off: after a new start, or with a save
// made before this was ported. The only power event of the DLC turns 6 on, so nothing is overruled. Traps are switched one by
// one by scripts later, so they are only set here, together with the powers. The undo (0x8268DAC0) is not needed: the managers
// belong to the DLC's world.
typedef uint8_t*(__cdecl* MgrFn)(void* world);
constexpr uint32_t kDlcPowersManager = 0x60ae0057, kLastRegion = 0x60ae004e;
void StartDlcGame() {
  uint8_t* mgr = ((MgrFn)Sym("PowersMgr_Get"))(nullptr);
  if (!mgr || ObjId(mgr) != kDlcPowersManager) return;
  auto** pw = *(uint8_t***)(mgr + 0x10);
  uint32_t np = *(uint32_t*)(mgr + 0x14) & 0x3fff;
  bool off = false;
  for (uint32_t i = 0; i < np; i++) off |= *(uint32_t*)(pw[i] + 4) - 1 < 5 && !pw[i][0x18];
  auto* game = ((uint8_t* (*)())Sym("PopGamePlayMgr_Get"))();
  if (!game || (!off && *(uint32_t*)(game + 0x164) == 4)) return;
  *(uint32_t*)(game + 0x13c) = kLastRegion;  // where the story leads (area 11)
  *(uint32_t*)(game + 0x164) = 4;            // story progress
  if (!off) return;
  uint8_t* traps = ((MgrFn)Sym("TrapsMgr_Get"))(nullptr);
  uint32_t n = traps ? *(uint32_t*)(traps + 0x14) & 0x3fff : 0;
  for (uint32_t i = 0; i < n; i++) {
    ((void(__thiscall*)(void*, uint32_t))Sym("Trap_SetEnabled"))((*(void***)(traps + 0x10))[i], 1);
    ((void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t, uint32_t))Sym("TrapsMgr_SetEnabled"))(traps, i, 1, 0, 0);
  }
  for (uint32_t i = 0; i < np; i++) {
    uint32_t type = *(uint32_t*)(pw[i] + 4);
    if (type - 1 >= 5) continue;
    ((void(__thiscall*)(void*, uint32_t))Sym("Power_SetEnabled"))(pw[i], 1);
    ((void(__thiscall*)(void*, uint32_t, uint32_t))Sym("PowersMgr_SetEnabled"))(mgr, type, 1);
  }
  Log("energize: Epilogue gameplay started, %u traps on", n);
  LogPowers("now", mgr);
}

constexpr uint32_t kEnergizeParams = 0xf61cdf0b, kEnergizeObject = 0xcf2d0f0a, kComponent = 0xcb0f23f4;

typedef uint8_t*(__thiscall* GetComponentFn)(void* entity, ClassDesc* desc);
uint8_t* PlateOf(void* entity) {
  static ClassDesc* d;
  if (!d) d = FindClass(0x183a1d0f);  // MagicPlateComponent
  return entity && d ? ((GetComponentFn)Sym("Entity_GetComponent"))(entity, d) : nullptr;
}
uint8_t* EnergizeParams(uint8_t* plate) {  // nullptr when the plate has another power
  auto* params = plate ? *(uint8_t**)(plate + 0x18) : nullptr;
  if (!params) return nullptr;
  auto* d = ((ClassDesc * (__thiscall*)(void*))(*(void***)params)[5])(params);  // slot 5 = GetClassDesc
  return d && d->id == kEnergizeParams ? params : nullptr;
}

struct Timer {
  uint64_t due;
};  // 0 = stopped
struct Wall {
  uint32_t entity;
  float delay, lead, duration;
  Timer appear, warn, end;
  bool princeWasOn, elikaDone;  // +0x37, +0x38
  void* fx[2];                  // handles of the running appearance and warning effects
  bool off;                     // turned off once (TU +0xA8)
};
constexpr int kMaxWalls = 12, kMaxPlates = 24;
struct Plate {
  uint32_t entity;
  uint8_t* seen;  // component of the last frame, only compared
  uint32_t fx[2];
  int n;
  Wall w[kMaxWalls];
};
Plate g_plates[kMaxPlates];
int g_plateCount;

// The hooks run inside the engine; they only queue ids for the tick.
CRITICAL_SECTION g_lock;
uint32_t g_newPlates[kMaxPlates], g_launches[8];
int g_newCount, g_launchCount;
void Queue(uint32_t* q, int& n, int max, uint32_t id) {
  if (!id) return;
  EnterCriticalSection(&g_lock);
  bool have = false;
  for (int i = 0; i < n; i++) have |= q[i] == id;
  if (!have && n < max) q[n++] = id;
  LeaveCriticalSection(&g_lock);
}

// Bytes after the Rebound part: u32 fx, u32 fx, 3 x u32 seed count, u32 n, n x {u8 0, u32 id, u32 class, u32 len, body}.
// Body: u32 entity, 3 x u8, 3 x u32 seed count, u32 fx, u32 fx, f32 delay, f32 lead, f32 duration.
bool ParsePlate(Plate& p, void* params) {
  uint32_t len;
  const uint8_t* b = DlcOpaqueBlob(params, &len);
  uint32_t h[6];
  if (!b || len < sizeof h) return false;
  memcpy(h, b, sizeof h);
  if (h[2] || h[3] || h[4] || h[5] > kMaxWalls || len != sizeof h + h[5] * 52) return false;
  p.fx[0] = h[0];
  p.fx[1] = h[1];
  p.n = 0;
  for (b += sizeof h; p.n < (int)h[5]; b += 52) {
    uint32_t o[3], fx[2];
    memcpy(o, b + 1, sizeof o);
    memcpy(fx, b + 32, sizeof fx);
    if (b[0] || o[1] != kEnergizeObject || o[2] != 39 || fx[0] || fx[1]) return false;
    Wall& w = p.w[p.n++];
    w = {};
    memcpy(&w.entity, b + 13, 4);
    memcpy(&w.delay, b + 40, 12);
  }
  return true;
}

// The two effects are only named in the opaque part of the params, so nothing else keeps them in memory once their area has
// loaded. All plates share them. Held from the load of a plate's data until the last plate is gone.
void* g_fxHold[2];
uint32_t g_fxHeld[2];
bool g_fxFresh;  // data loaded, its plate not registered yet
typedef void*(__thiscall* HandleByIdFn)(void* registry, uint32_t id, uint32_t flag);

typedef void(__cdecl* FxPlayFn)(void** outHandle, void* fx, void* entity);
typedef void(__cdecl* FxStopFn)(void** handle, void* entity);
typedef void(__thiscall* HandleReleaseFn)(void** handle);
void StopFx(Wall& w, void* entity) {
  for (void*& h : w.fx) {
    if (!h) continue;
    if (entity) ((FxStopFn)Sym("FX_Stop"))(&h, entity);
    ((HandleReleaseFn)Sym("Handle_Release"))(&h);
    h = nullptr;
  }
}
void PlayFx(Wall& w, int i, uint32_t fxId, void* entity) {
  void* fx = ObjById(fxId);
  if (!fx) {
    Log("energize: effect %08x is not loaded", fxId);
    return;
  }
  void* h = nullptr;
  ((FxPlayFn)Sym("FX_Play"))(&h, fx, entity);
  if (w.fx[i]) ((HandleReleaseFn)Sym("Handle_Release"))(&w.fx[i]);
  w.fx[i] = h;
}

void TurnOff(void* entity) {  // what an ActivateEvent {TurnOff, Component} does (0x96B8E0)
  ((void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t))(*(void***)entity)[19])(entity, 1, kComponent, 0);
}

// Entity +0xA4: bounds {min xyz, max xyz, u32 kind, matrix*}, kind 0 = box, 1 = sphere {centre, radius}. With a matrix they
// are in its space (TU 0x82255C70): rows at +0, +0x10, +0x20, position at +0x30.
bool Near(const uint8_t* entity, const float* p, float r) {
  auto* b = (const float*)(entity + 0xa4);
  auto* m = *(const float* const*)(entity + 0xc0);
  float q[3] = {p[0], p[1], p[2]}, scale[3] = {1, 1, 1};
  if (m) {
    float d[3] = {p[0] - m[12], p[1] - m[13], p[2] - m[14]};
    for (int i = 0; i < 3; i++) {
      const float* row = m + 4 * i;
      float len2 = row[0] * row[0] + row[1] * row[1] + row[2] * row[2];
      if (len2 <= 0) return false;
      q[i] = (d[0] * row[0] + d[1] * row[1] + d[2] * row[2]) / len2;
      scale[i] = sqrtf(len2);
    }
  }
  float d2 = 0;
  bool sphere = *(const uint32_t*)(entity + 0xbc) == 1;
  for (int i = 0; i < 3; i++) {
    float d = sphere ? q[i] - b[i] : q[i] < b[i] ? b[i] - q[i] : q[i] > b[i + 3] ? q[i] - b[i + 3] : 0;
    d2 += d * d * scale[i] * scale[i];
  }
  if (sphere) r += b[3] * scale[0];
  return d2 <= r * r;
}

struct Actor {
  uint8_t* entity;
  int mode;
  bool magic;
  int magicStep;
  const float* magicTarget;
};
Actor GetActor(const char* global) {
  Actor a = {nullptr, -1, false, 0, nullptr};
  auto* m = *(uint8_t**)Sym(global);
  a.entity = m ? (uint8_t*)HObj(*(void**)(m + 0x10)) : nullptr;
  if (!a.entity) return a;
  void* actor = ((void*(__thiscall*)(void*))Sym("Entity_GetActor"))(a.entity);
  if (!actor) return a;
  void* mc = ((void*(__thiscall*)(void*))(*(void***)actor)[64])(actor);
  if (!mc) return a;
  a.mode = ((int(__thiscall*)(void*, int))Sym("Actor_MoveMode"))(mc, 1);
  if (a.mode != 8) return a;
  auto* x = ((uint8_t*(__thiscall*)(void*))(*(void***)mc)[25])(mc);
  uint8_t* st = x ? *(uint8_t**)(x + 0x58) : nullptr;
  if (!st) return a;
  st += 0x590;
  a.magic = st[0xc] != 0;
  a.magicStep = *(int*)(st + 0x90);
  a.magicTarget = (const float*)(st + 0x1c0);
  return a;
}

// Is anyone on the wall? Movement modes: 0xA, 0xB, 0xE = on a surface, 8 = flying from a plate.
bool Occupied(Wall& w, uint8_t* e, const Actor& prince, const Actor& elika) {
  bool on = false;
  const Actor& p = prince;
  if (p.mode == 0xa || p.mode == 0xb || p.mode == 0xe) on = Near(e, (float*)(p.entity + 0x40), 4.0f);
  else if (p.mode == 8 && p.magic && (p.magicStep == 0 || p.magicStep == 1)) on = Near(e, p.magicTarget, 0.5f);
  if (on && !w.princeWasOn) Log("energize: the Prince is on wall %08x", w.entity);
  if (on) w.princeWasOn = true;
  const Actor& k = elika;
  if (k.mode == 0xa || k.mode == 0xb) {
    if (Near(e, (float*)(k.entity + 0x40), 4.0f)) on = w.elikaDone = true;
  } else if (!k.entity || k.mode == 0x1c || k.mode == 0xe) {
    if (w.princeWasOn) w.elikaDone = true;
  } else if (k.mode == 8 && w.princeWasOn && k.magic && k.magicStep == 1 && !Near(e, k.magicTarget, 0.5f)) {
    w.elikaDone = true;
  }
  return on;
}

uint64_t Now() { return *(uint64_t*)Sym("g_GameClock"); }  // 30000 per second
uint64_t Ticks(float s) { return s > 0 ? (uint64_t)(s * 30000.0f) : 0; }

void StartWall(Wall& w, uint8_t* e, uint64_t now) {
  if (e) TurnOff(e);
  StopFx(w, e);
  w.appear.due = now + Ticks(w.delay);
  w.warn.due = now + Ticks(w.delay + w.duration - w.lead);
  w.end.due = now + Ticks(w.delay + w.duration);
  w.princeWasOn = w.elikaDone = false;
}

void UpdateWall(Plate& p, Wall& w, const Actor& prince, const Actor& elika, uint64_t now) {
  if (w.off && !w.end.due) return;
  auto* e = (uint8_t*)ObjById(w.entity);
  if (!e || !*(void**)(e + 0x74)) return;  // not loaded or not in the world
  if (!w.off) {
    w.off = true;
    TurnOff(e);
    Log("energize: wall %08x turned off", w.entity);
  }
  if (w.appear.due && now >= w.appear.due) {
    w.appear.due = 0;
    PlayFx(w, 0, p.fx[0], e);
    Log("energize: wall %08x appears (effect %s), matrix %p of %p", w.entity, w.fx[0] ? "ok" : "FAILED", *(void**)(e + 0xc0), e);
  }
  if (w.warn.due && now >= w.warn.due) {
    w.warn.due = 0;
    PlayFx(w, 1, p.fx[1], e);
    Log("energize: wall %08x warns (effect %s)", w.entity, w.fx[1] ? "ok" : "FAILED");
  }
  if (w.appear.due || !w.end.due) return;
  bool on = Occupied(w, e, prince, elika);
  if (now < w.end.due || on || (w.princeWasOn && !w.elikaDone)) return;
  w.end.due = 0;
  StopFx(w, e);
  Log("energize: wall %08x disappears%s", w.entity, w.princeWasOn ? " (was used)" : "");
}

void ReleaseEffects() {
  EnterCriticalSection(&g_lock);
  bool drop = !g_fxFresh && g_fxHold[0];
  void* h[2] = {g_fxHold[0], g_fxHold[1]};
  if (drop) g_fxHold[0] = g_fxHold[1] = nullptr;
  LeaveCriticalSection(&g_lock);
  if (!drop) return;
  for (void*& x : h) ReleaseLoaded(x);
  Log("energize: no plates left, effects released");
}

void DropPlate(int i, const char* why) {
  Log("energize: plate %08x dropped (%s)", g_plates[i].entity, why);
  for (int k = 0; k < g_plates[i].n; k++) StopFx(g_plates[i].w[k], ObjById(g_plates[i].w[k].entity));
  g_plates[i] = g_plates[--g_plateCount];
}

typedef void(__thiscall* RegisterFn)(uint8_t* mgr, uint8_t* plate);
RegisterFn g_register;
void __fastcall RegisterHook(uint8_t* mgr, void*, uint8_t* plate) {
  g_register(mgr, plate);
  if (EnergizeParams(plate)) Queue(g_newPlates, g_newCount, kMaxPlates, ObjId(*(void**)(plate + 8)));
}

typedef void(__thiscall* LaunchFn)(uint8_t* self);
LaunchFn g_launch;
void __fastcall LaunchHook(uint8_t* self, void*) {
  void* entity = HObj(*(void**)(self + 0x60));
  bool energize = EnergizeParams(PlateOf(entity)) != nullptr;
  uint32_t id = energize ? ObjId(entity) : 0;
  void* who = nullptr;  // as 0x5A86A0 finds the player's entity
  if (energize) {
    auto* a = ((uint8_t*(__thiscall*)(void*))(*(void***)self)[2])(self);
    void* mc = a ? *(void**)(a + 0x48) : nullptr;
    auto* x = mc ? ((uint8_t*(__thiscall*)(void*))(*(void***)mc)[25])(mc) : nullptr;
    who = x ? *(void**)(x + 4) : nullptr;
  }
  g_launch(self);
  if (!energize) return;
  auto* pm = *(uint8_t**)Sym("g_PrincePtr");
  bool prince = who && pm && HObj(*(void**)(pm + 0x10)) == who;
  Log("energize: launch from plate %08x by %s", id, prince ? "the Prince" : "someone else");
  if (prince) RouteEvent("plate", "%08x", id), HandsLaunched();
  if (prince) Queue(g_launches, g_launchCount, 8, id);
}

}  // namespace

void EnergizeParamsLoaded(const uint8_t* blob, uint32_t len) {
  uint32_t id[2];
  if (len < sizeof id) return;
  memcpy(id, blob, sizeof id);
  EnterCriticalSection(&g_lock);
  g_fxFresh = true;
  for (int i = 0; i < 2; i++) {
    if (!g_fxHold[i] && id[i]) {
      g_fxHeld[i] = id[i];
      g_fxHold[i] = ((HandleByIdFn)Sym("LoadedObj_GetHandleById"))((void*)Sym("g_LoadedObjRegistry"), id[i], 0);
    } else if (id[i] != g_fxHeld[i]) Log("energize: effect %08x is not held (another one is)", id[i]);
  }
  LeaveCriticalSection(&g_lock);
}

void EnergizeTick() {
  if (!g_register) return;
  auto* pm = *(uint8_t**)Sym("g_PrincePtr");
  if (pm && HObj(*(void**)(pm + 0x10))) StartDlcGame();
  uint32_t add[kMaxPlates], go[8];
  EnterCriticalSection(&g_lock);
  int na = g_newCount, ng = g_launchCount;
  memcpy(add, g_newPlates, na * 4);
  memcpy(go, g_launches, ng * 4);
  g_newCount = g_launchCount = 0;
  LeaveCriticalSection(&g_lock);
  for (int i = 0; i < na; i++) {
    int k = 0;
    while (k < g_plateCount && g_plates[k].entity != add[i]) k++;
    if (k < g_plateCount || g_plateCount == kMaxPlates) continue;
    uint8_t* plate = PlateOf(ObjById(add[i]));
    uint8_t* params = EnergizeParams(plate);
    Plate& p = g_plates[g_plateCount];
    p = {};
    p.entity = add[i];
    p.seen = plate;
    bool ok = params && ParsePlate(p, params);
    Log("energize: plate %08x: %s, %d walls", p.entity, ok ? "ok" : "data NOT understood", p.n);
    if (ok) g_plateCount++;
  }
  if (na) g_fxFresh = false;
  if (!g_plateCount) {
    ReleaseEffects();
    return;
  }
  uint64_t now = Now();
  Actor prince = GetActor("g_PrincePtr"), elika = GetActor("g_ElikaPtr");
  for (int i = g_plateCount - 1; i >= 0; i--) {
    Plate& p = g_plates[i];
    uint8_t* plate = PlateOf(ObjById(p.entity));
    if (plate != p.seen || !EnergizeParams(plate)) {
      uint32_t id = p.entity;
      DropPlate(i, "unloaded");
      if (plate) Queue(g_newPlates, g_newCount, kMaxPlates, id);  // loaded again since the last frame
      continue;
    }
    if (plate[0xc] != 0xff) continue;  // component off: the engine would not update it
    for (int k = 0; k < ng; k++)
      if (go[k] == p.entity)
        for (int j = 0; j < p.n; j++) StartWall(p.w[j], (uint8_t*)ObjById(p.w[j].entity), now);
    for (int j = 0; j < p.n; j++) UpdateWall(p, p.w[j], prince, elika, now);
  }
}

void InstallEnergizeHooks() {
  InitializeCriticalSection(&g_lock);
  g_launch = (LaunchFn)Detour(Sym("Plate_Launch"), (void*)&LaunchHook, 5, nullptr);
  g_register = (RegisterFn)Detour(Sym("PowersMgr_Register"), (void*)&RegisterHook, 5, nullptr);
  Log("energize: hooks %s %s", g_launch ? "ok" : "FAIL", g_register ? "ok" : "FAIL");
}
