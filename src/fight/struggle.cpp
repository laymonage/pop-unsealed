// Ledge/wall struggle with the Mourning King (button mash with crossed swords).
// Struggle object: +0xc winning-side actor, +0x10 losing-side actor (mgr actors: +0 entity handle, +0x240 action player,
// +0x248 DuelPack), +0x14 the Prince's actor, +0x1c Elika's actor when she takes part, +0x2c result (>= 1: +0xc won), +0x60 the
// Prince's strength (0 = cannot win), +0x70 IngredientProjectionType (1 wall, 2 ledge, 3 goo, 4 breakable).
// Against some enemies the disc code needs Elika: without her the Prince's strength is 0 and the struggle is lost at once.
// The title update skips that when the arena's EnemySpawnEvent has f[3] set, and takes the actions from the struggle lists of the
// two DuelPackAddons (TU 825F91B8, 826354B0). Notes: notes/clash.md.
#include "fight/actions.h"
#include "dlc/classes.h"
#include "fight/duel.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "fight/shapeshift.h"
#include "trainer/trainer.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>

namespace {

constexpr uint32_t kStruggleActionAddon = 0x326fb7e9;

void* HandleObj(const void* h) {
  auto* p = (const uint32_t*)h;
  return p && (p[2] & 0x10000000) ? (void*)p[0] : nullptr;
}
void* ActorEntity(uint8_t* actor) { return actor ? HandleObj(*(void**)actor) : nullptr; }

// NPC subtype as the alternate-action lookup sees it (0x7DDD40).
int AlternateSubType(void* entity) {
  int t = *(int*)((uint8_t*)entity + 0xc4 + 8);  // EntityDescriptor subtype (0x58BC40)
  return t >= 0xf && t <= 0x11 ? 8 : t == 0x12 ? 0xd : t;
}

struct Reader {
  const uint8_t *p, *end;
  bool ok = true;
  uint32_t U32() {
    uint32_t v = 0;
    if (end - p < 4) {
      ok = false;
      return 0;
    }
    memcpy(&v, p, 4);
    p += 4;
    return v;
  }
  uint8_t U8() {
    if (p >= end) {
      ok = false;
      return 0;
    }
    return *p++;
  }
  void OffSets() {  // ActionOffSet: id, class, three null links in all known data
    U32();
    U32();
    for (int i = 0; i < 3; i++)
      if (U8() != 3) ok = false;
  }
};

// The action id for `type` in struggle list `list` (0 = TU +2740, 1 = +2760) of a DuelPackAddon, 0 if there is none.
// The lists end the blob: u32 n, n x {u8 tag 0, id, class, u32 len, u32 type, DuelAction}.
uint32_t StruggleActionId(void* pack, int list, int type, int enemySubType) {
  uint32_t len;
  const uint8_t* b = pack ? DlcOpaqueBlob(pack, &len) : nullptr;
  if (!b) return 0;
  for (uint32_t i = 9; i + 4 <= len; i++) {
    uint32_t v;
    memcpy(&v, b + i, 4);
    if (v != kStruggleActionAddon) continue;
    Reader r{b + i - 9, b + len};
    for (int l = 0; l <= list; l++) {
      uint32_t n = r.U32();
      for (uint32_t k = 0; k < n && r.ok; k++) {
        if (r.U8() != 0) return 0;
        r.U32();
        r.U32();
        uint32_t size = r.U32();
        if (!r.ok || size > (uint32_t)(r.end - r.p)) return 0;
        Reader e{r.p, r.p + size};
        r.p += size;
        if ((int)e.U32() != type || l != list) continue;
        e.U32();
        e.U32();
        e.U32();  // DuelAction id, class, weight
        uint32_t action = e.U32();
        e.OffSets();
        for (uint32_t alts = e.U32(); alts && e.ok; alts--) {
          if (e.U8() != 0) return 0;
          e.U32();
          e.U32();
          int sub = (int)e.U32();
          uint32_t alt = e.U32();
          e.OffSets();
          if (e.ok && sub == enemySubType) return alt;
        }
        return e.ok ? action : 0;
      }
    }
    return 0;
  }
  return 0;
}

bool KingFight() { return DuelEventFlag(3); }
const uint8_t* g_alone;  // cheat: the struggle that the Prince wins without Elika, although she is needed
bool Alone(const uint8_t* s) { return KingFight() || g_alone == s; }

typedef uint8_t(__thiscall* NeedsElikaFn)(void* data, int subType);
NeedsElikaFn g_needsElika;
uint8_t __fastcall NeedsElikaHook(void* data, void*, int subType) {
  uint8_t r = g_needsElika(data, subType);
  if (r && (KingFight() || g_alone)) {
    Log("struggle: enemy subtype %d needs Elika: skipped (%s)", subType, g_alone ? "cheat" : "EnemySpawnEvent f3");
    return 0;
  }
  return r;
}

typedef uint8_t(__thiscall* IsImmuneFn)(void* pack, int weakState);
IsImmuneFn g_isImmune;  // called at the three places where the TU also tests f[5]
uint8_t __fastcall IsImmuneHook(void* pack, void*, int weakState) { return g_isImmune(pack, weakState) || DuelEventFlag(5) ? 1 : 0; }

void LogStruggle(const char* what, uint8_t* s) {
  Log("struggle %s: type %d, Prince %s, Elika %p, strength %g, result %g, +5c %d +6d %d, flag3 %d", what, *(int*)(s + 0x70),
      *(void**)(s + 0xc) == *(void**)(s + 0x14) ? "attacks" : "defends", *(void**)(s + 0x1c), *(float*)(s + 0x60), *(float*)(s + 0x2c),
      s[0x5c], s[0x6d], KingFight());
}

typedef uint8_t(__thiscall* InitFn)(uint8_t* s);
InitFn g_init;
uint8_t __fastcall InitHook(uint8_t* s, void*) {
  float strength = *(float*)(s + 0x60);
  g_alone = nullptr;
  uint8_t r = g_init(s);
  // The Prince attacks the King, but Elika is down: he would lose at once.
  auto* enemy = (uint8_t*)ActorEntity(*(uint8_t**)(s + 0x10));
  if (r && TrainerOneHitKill() && *(void**)(s + 0xc) == *(void**)(s + 0x14) && *(float*)(s + 0x60) == 0 && enemy &&
      AlternateSubType(enemy) == 0xd) {
    g_alone = s;
    *(float*)(s + 0x60) = strength;
    r = g_init(s);
  }
  LogStruggle(r ? "init" : "init refused", s);
  return r;
}

uint8_t* g_starting;
bool g_seen;
typedef void(__thiscall* StartFn)(uint8_t* s);
StartFn g_start;
void __fastcall StartHook(uint8_t* s, void*) {
  LogStruggle("start", s);
  g_seen = true;
  g_starting = s;
  g_start(s);
  g_starting = nullptr;
}
typedef void(__thiscall* EndFn)(uint8_t* s, uint32_t playActions);
EndFn g_end;
bool g_noEvents;
bool g_testWall;  // UNSEALED_TEST_SHIFTWALL: a won wall struggle counts as well
void __fastcall EndHook(uint8_t* s, void*, uint32_t playActions) {
  LogStruggle("end", s);
  g_alone = nullptr;
  g_seen = false;
  // The Prince has won at a ledge: the Warrior does not fall but becomes the Hunter (TU 825F9E40, and 82635B30 without the events).
  if ((playActions & 0xff) && *(void**)(s + 0xc) == *(void**)(s + 0x14) && *(float*)(s + 0x2c) >= 1 &&
      (*(int*)(s + 0x70) == 2 || g_testWall) && ShapeShiftAfterLedge()) {
    g_noEvents = true;
    g_end(s, 0);
    g_noEvents = false;
    ((void(__thiscall*)(void*))(*(void***)s)[0x34 / 4])(s);
    s[8] = 1;
    s[0x6c] = 1;
    ShapeShiftRequest(true);
    return;
  }
  g_end(s, playActions);
}
typedef void(__thiscall* SendFn)(void* m, int type, void* entity, float f, int i);
void __fastcall EndEventHook(void* m, void*, int type, void* entity, float f, int i) {
  if (!g_noEvents) ((SendFn)Sym("DuelMgr_SendEvent"))(m, type, entity, f, i);
}

typedef void(__thiscall* PlayFn)(void* player, uint32_t actionId, uint32_t, uint32_t, uint32_t);
void Play(void* player, uint32_t action, uint32_t a, uint32_t b, uint32_t c, int list) {
  uint8_t* s = g_starting;
  uint8_t* actor = s ? *(uint8_t**)(s + (list ? 0x10 : 0xc)) : nullptr;
  if (actor && !*(void**)(s + 0x1c) && Alone(s)) {
    bool prince = actor == *(uint8_t**)(s + 0x14);
    void* pack = *(void**)(actor + 0x248);
    uint32_t len;
    // The Prince keeps his native DuelPack on PC; the TU replaces it with his addon.
    if (prince && pack && !DlcOpaqueBlob(pack, &len)) pack = DuelObjById(kPrinceDuelPackAddon);
    void* enemy = ActorEntity(*(uint8_t**)(s + (prince == !list ? 0x10 : 0xc)));
    uint32_t id = enemy ? StruggleActionId(pack, list, *(int*)(s + 0x70), AlternateSubType(enemy)) : 0;
    Log("struggle: %s action %08x -> %08x", prince ? "Prince's" : "King's", action, id);
    if (id) action = id;
  }
  ((PlayFn)Sym("Action_Play"))(player, action, a, b, c);
}
void __fastcall PlayLoserHook(void* p, void*, uint32_t action, uint32_t a, uint32_t b, uint32_t c) { Play(p, action, a, b, c, 1); }
void __fastcall PlayWinnerHook(void* p, void*, uint32_t action, uint32_t a, uint32_t b, uint32_t c) { Play(p, action, a, b, c, 0); }

}  // namespace

bool StruggleSeen(bool reset) { return reset ? g_seen = false : g_seen; }

void InstallStruggleHooks() {
  g_testWall = GetEnvironmentVariableA("UNSEALED_TEST_SHIFTWALL", nullptr, 0) != 0;
  InstallActionHooks();
  // The first two Action_Play calls of Struggle_Start: actor +0x10, then actor +0xc.
  uintptr_t start = Sym("Struggle_Start"), play = Sym("Action_Play"), site[2] = {};
  int n = 0;
  for (uintptr_t p = start; p < start + 0x100 && n < 2; p++)
    if (*(uint8_t*)p == 0xe8 && p + 5 + *(int32_t*)(p + 1) == play) site[n++] = p;
  if (n == 2) {
    RedirectCall(site[0], (void*)&PlayLoserHook);
    RedirectCall(site[1], (void*)&PlayWinnerHook);
  }
  // Struggle_End tells both fighters who won.
  uintptr_t end = Sym("Struggle_End"), send = Sym("DuelMgr_SendEvent");
  int sends = 0;
  for (uintptr_t p = end; p < end + 0x200 && sends < 2; p++)
    if (*(uint8_t*)p == 0xe8 && p + 5 + *(int32_t*)(p + 1) == send) {
      RedirectCall(p, (void*)&EndEventHook);
      sends++;
    }
  if (sends != 2) Log("struggle: %d events found at the end, not 2", sends);
  g_needsElika = (NeedsElikaFn)Detour(Sym("StruggleData_NeedsElika"), (void*)&NeedsElikaHook, 6, nullptr);
  g_isImmune = (IsImmuneFn)Detour(Sym("DuelPack_IsImmune"), (void*)&IsImmuneHook, 6, nullptr);
  g_init = (InitFn)Detour(Sym("Struggle_Init"), (void*)&InitHook, 5, nullptr);
  g_start = (StartFn)Detour(start, (void*)&StartHook, 6, nullptr);
  g_end = (EndFn)Detour(Sym("Struggle_End"), (void*)&EndHook, 6, nullptr);
  Log("struggle hooks: %s, %d actions", g_needsElika && g_isImmune && g_init && g_start && g_end ? "ok" : "FAIL", n);
}
