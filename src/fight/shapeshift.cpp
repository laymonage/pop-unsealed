// Shape-shifting (TU CGST_ShapeShift_*): in arenas with EnemySpawnEvent f1 the enemy changes between the Warrior (BigDefense) and the Hunter.
// The arena has one spawner for each. Warrior -> Hunter: the Prince wins a ledge struggle against him (TU 825F9E40). Hunter -> Warrior: some
// time after he came, once the Prince is far enough away (TU 826E5550), and when Elika has saved the Prince (goal event 27, TU 82742FE4).
// It is an interaction of the duel manager, type 0x20 in the TU (vtable 8205E598); as with the clash (clash.cpp) the object is one of type 4 with
// its own vtable, and the states run from ShapeShiftTick: both fighters play the start action; the enemy is removed and the arena's next spawner
// asked for its NPC; that one gets the old one's place, health and turn and both play the end action. Notes: notes/clash.md.
#include "fight/shapeshift.h"
#include "fight/clash.h"
#include "dlc/dlcworld.h"
#include "fight/duel.h"
#include "fight/duelevents.h"
#include "core/engine.h"
#include "fight/fighters.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

using namespace fighters;

namespace {

constexpr int kHunter = 7, kWarrior = 9;
constexpr float kLoadTime = 0.1f;  // from the old enemy's removal to the request for the new one, the same in all packs
constexpr int kShift = 0x13d, kShiftStart = 0x13e, kShiftStartEnd = 0x13f, kShiftLoad = 0x140, kShiftStop = 0x142;

// ShapeShift of the DuelPackAddons (action ids). The Prince's (and Elika's) start and loop go by the old enemy, the end by the new one.
struct Form {
  int subType;
  const char* name;
  uint32_t start, end, princeStart, princeLoop, princeEnd;
  float seconds[5],
      dist[5];  // by difficulty (duel manager +0x880): time until he changes, and the distance needed for it (GoDuelDataAddon)
};
const Form kForms[] = {
    {kHunter, "Hunter", 0xe16980d0, 0xe2e55f7f, 0xe16980bb, 0xe16980bd, 0xe2e55f74, {15, 25, 20, 15, 15}, {8, 8, 8, 8, 12}},
    {kWarrior, "Warrior", 0xe2e55f86, 0xe16980ca, 0xe2e55f72, 0xe2e55f73, 0xe16980be, {}, {}},
};
const Form* FormOf(uint8_t* m) {
  uint8_t* e = Entity(Foe(m));
  for (const Form& f : kForms)
    if (e && f.subType == *(int*)(e + 0xc4 + 8)) return &f;
  return nullptr;
}

enum Step { kNone, kWaiting, kStart, kGone, kLoading, kEnd, kOver };
struct {
  uint8_t* obj;  // the interaction, owned by the duel manager
  Step step;
  const Form* from;
  uint8_t *prince, *elika;
  alignas(16) float place[4][4];  // the old enemy's matrix
  int health, healthCap;
  double next;
  uint8_t wait;  // the enemy slot's +0x259
} g;
bool g_afterLedge;       // TU manager +0xba9: from the won struggle until the new enemy is there
const void* g_newcomer;  // the last enemy that came from a shape-shift
struct {
  void* who;
  double since;
} g_timer;
float
    g_testEvery;  // UNSEALED_TEST_SHIFT=seconds: shift that often, in both directions; negative: only the Warrior, the Hunter keeps to his rules
void* g_vtable[10];

void Go(Step s) {
  static const char* const names[] = {"none", "waiting", "start", "old enemy gone", "loading", "end", "over"};
  Log("shift: %s", names[s]);
  g.step = s;
}

// The goal of the enemy's behaviour (part 8), as in 0x82CD30. +0x76c = how far his health may be restored (-1 = fully).
uint8_t* Goal(void* entity) {
  void* b = entity ? ((void*(__thiscall*)(void*))Sym("Entity_GetBehavior"))(entity) : nullptr;
  void* part = b ? ((void*(__thiscall*)(void*, int))Sym("Behavior_GetPart"))(b, 8) : nullptr;
  return part ? ((uint8_t*(__thiscall*)(void*))(*(void***)part)[0x44 / 4])(part) : nullptr;
}
int Health(uint8_t* actor) {
  void* h = *(void**)(actor + 0x254);
  return h ? ((int(__thiscall*)(void*))(*(void***)h)[2])(h) : -1;
}
void SetHealth(uint8_t* actor, int v) {
  void* h = *(void**)(actor + 0x254);
  if (h && v >= 0) ((void(__thiscall*)(void*, int))(*(void***)h)[3])(h, v);
}
// "Out of the fight": the behaviour does nothing of its own (TU 826CD778).
void SetOut(uint8_t* m, void* entity, bool out) { ((void(__thiscall*)(void*, void*, int))Sym("DuelMgr_SetSidekickOut"))(m, entity, out); }
// While set, the end of the enemy's fight behaviour does not end the duel (0x802230, TU 8271FBF8: behaviour +0x7c).
void KeepDuel(uint8_t* m, bool on) {
  if (auto* iface = *(uint8_t**)(Foe(m) + 0x244)) iface[0x10] = on;
}
bool WithElika(uint8_t* m) {
  uint8_t* s = Sidekick(m);
  return g.elika && g.elika == Entity(s) && s[0x25a] && *(void**)(s + 0x240) && *(void**)(s + 0x244);
}
void States(uint8_t* m, int step) {
  SetState(Prince(m), kShift, step);
  SetState(Foe(m), kShift, step);
}
void PlayPrince(uint8_t* m, uint32_t action, bool again = false) {
  Play(Prince(m), action, again);
  if (WithElika(m)) Play(Sidekick(m), action, again);
}

// ---- the interaction's virtual functions ----
uint8_t __fastcall Init(uint8_t* self, void*, uint8_t* m) {
  *(uint8_t**)(self + 4) = m;
  if (!EpilogueActive() || !Usable(Prince(m)) || !Usable(Foe(m))) return 0;
  const Form* f = FormOf(m);
  if (!f) return 0;
  g = {};
  g.obj = self;
  g.from = f;
  uint8_t* s = Sidekick(m);
  // TU 826CE468: not while the Prince is held or carried in a way that takes Elika (interface slot 0x100 of the Prince's partner).
  if (Entity(s) && s[0x25a] && *(void**)(s + 0x244) && !(Call(s, 0x100) & 0xff)) g.elika = Entity(s);
  typedef void(__thiscall * SendFn)(uint8_t*, int, void*, float, int);
  ((SendFn)Sym("DuelMgr_SendEvent"))(m, 0x24, Entity(Prince(m)), 0, 0);
  ((SendFn)Sym("DuelMgr_SendEvent"))(m, 0x24, Entity(Foe(m)), 0, 0);
  Log("shift: the %s changes (health %d, distance %.1f, states %d %d, Elika %s)%s", f->name, Health(Foe(m)), Dist(m), State(Prince(m)),
      State(Foe(m)), g.elika ? "too" : "no", g_afterLedge ? ", after the ledge" : "");
  Go(kWaiting);
  return 1;
}
uint8_t __fastcall CanEnter(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  if (!Usable(Prince(m)) || !Usable(Foe(m))) return 0;
  if (WithElika(m) && !(Call(Sidekick(m), 0x88, 0x10) & 0xff)) return 0;
  return (Call(Prince(m), 0x88, kShapeShift) & 0xff) && (Call(Foe(m), 0x88, kShapeShift) & 0xff) ? 1 : 0;
}
void __fastcall Enter(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  Call(Prince(m), 0x8c);
  Call(Foe(m), 0x8c);
  g.prince = Entity(Prince(m));
  HoldBody(g.prince);
  HoldBody(Entity(Foe(m)));
  if (WithElika(m)) {
    Call(Sidekick(m), 0x8c);
    HoldBody(g.elika);
  } else {
    g.elika = nullptr;
  }
  Prince(m)[0x25f] = Foe(m)[0x25f] = 1;
  States(m, kShiftStart);
  PlayPrince(m, g.from->princeStart);
  Play(Foe(m), g.from->start);
  Go(kStart);
}
uint8_t __fastcall CanLeave(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  if (!self[8]) return 0;
  for (uint8_t* a : {Prince(m), Foe(m), Sidekick(m)})
    if ((a != Sidekick(m) || WithElika(m)) && *(void**)(a + 0x244) && !(Call(a, 0x90) & 0xff)) return 0;
  return 1;
}
void Release(uint8_t* m) {
  if (g.prince && g.prince == Entity(Prince(m))) ReleaseBody(g.prince);
  if (g.elika && g.elika == Entity(Sidekick(m))) ReleaseBody(g.elika);
  if (Entity(Sidekick(m)) && Sidekick(m)[0x25a]) SetOut(m, Entity(Sidekick(m)), false);
}
void __fastcall Leave(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  for (uint8_t* a : {Prince(m), Foe(m), Sidekick(m)})
    if ((a != Sidekick(m) || WithElika(m)) && *(void**)(a + 0x244)) Call(a, 0x94);
  Release(m);
  Log("shift: left");
  g = {};
  g_afterLedge = false;
}

// ---- states ----
// TU 827F4388 and 82704C08: the old enemy leaves the interaction and is removed with its spawner's NPC.
void GiveBackWait(uint8_t* actor) { actor[0x259] = g.wait; }
void RemoveOld(uint8_t* m) {
  uint8_t *a = Foe(m), *e = Entity(a);
  States(m, kShiftLoad);
  Call(a, 0x94);
  g.health = Health(a);
  uint8_t* goal = Goal(e);
  g.healthCap = goal ? *(int*)(goal + 0x76c) : -1;
  memcpy(g.place, e + 0x10, sizeof g.place);
  g.wait = a[0x259];
  Log("shift: %s removed (health %d, cap %d) at %.1f %.1f %.1f", g.from->name, g.health, g.healthCap, g.place[3][0], g.place[3][1],
      g.place[3][2]);
  g.next = Now() + kLoadTime;
  Go(kGone);
  if (!DuelDropEnemy()) return;
  // +0x25b stays: in areas 5 and 10 the new enemy first plays his entrance (the Hunter 3.6 s), as in the TU, behind the smoke (effects.cpp).
  a[0x259] = 0;  // the running fight (0x82D160) sets a new enemy up only then; the TU has a flag of its own, actor +0x35e
}
// TU 827F45F0 and 827E68C8.
void NewEnemy(uint8_t* m) {
  uint8_t *a = Foe(m), *e = Entity(a);
  GiveBackWait(a);
  Call(a, 0x8c);
  SetOut(m, e, false);
  SetHealth(a, g.health);
  ((void(__thiscall*)(void*, const float*))Sym("Entity_SetPosition"))(e, g.place[3]);
  alignas(16) float place[4][4];
  memcpy(place, g.place, sizeof place);
  ((void(__thiscall*)(void*, const void*))Sym("Entity_SetTransform"))(e, place);
  if (uint8_t* goal = Goal(e)) *(int*)(goal + 0x76c) = g.healthCap;
  const Form* f = FormOf(m);
  Log("shift: %s is there (health %d)", f ? f->name : "an unknown enemy", Health(a));
  g_newcomer = e;
  g_afterLedge = false;
  States(m, kShiftStop);
  if (f) {
    PlayPrince(m, f->princeEnd);
    Play(a, f->end);
  }
  Go(kEnd);
}
void Run(uint8_t* m) {
  switch (g.step) {
    case kStart:
      if (!Usable(Foe(m)) || !Done(Foe(m)) || !(Call(Foe(m), 0x90) & 0xff)) return;
      RemoveOld(m);
      return;
    case kGone:
      if (Now() >= g.next) {
        Go(kLoading);
        DuelNextEnemy();
      }
      [[fallthrough]];
    case kLoading:
      if (g_testEvery != 0 && Usable(Foe(m))) {
        static uint32_t last;
        uint32_t action = Current(Foe(m));
        if (action != last)
          Log("test: the new enemy: state %d, action %08x (%.2f s)", State(Foe(m)), action, action ? Length(Foe(m), action) : 0);
        last = action;
      }
      if (*(void**)(Prince(m) + 0x240) && Done(Prince(m))) PlayPrince(m, g.from->princeLoop, true);
      if (g.step == kLoading && Usable(Foe(m)) && (Call(Foe(m), 0x88, kShapeShift) & 0xff)) NewEnemy(m);
      return;
    case kEnd:
      if (!Usable(Foe(m)) || !Done(Prince(m)) || !Done(Foe(m))) return;
      States(m, kShiftStartEnd);  // as the TU does it (827E6A70)
      g.obj[8] = 1;
      Go(kOver);
      return;
    default: return;
  }
}

// ---- triggers ----
bool ShiftArena(uint8_t* m) {
  return m && EpilogueActive() && DuelEventFlag(1) && *(int*)(m + 0x34) == 0 && Usable(Prince(m)) && Usable(Foe(m));
}
bool TheEnemy(uint8_t* m, uint8_t* goal) { return *(uint8_t**)(goal + 0x14) == Entity(Foe(m)); }

// A step of the enemy's goal (0x806230, TU 826CB508); the TU's new step comes just before it. true = no attack now.
typedef uint8_t(__thiscall* StepFn)(uint8_t* goal);
StepFn g_step;
bool TimedShift(uint8_t* m, uint8_t* goal) {
  const Form* f = FormOf(m);
  if (!f || g.obj) return false;
  int level = *(int*)(m + 0x880);
  level = level < 0 ? 0 : level > 4 ? 4 : level;
  bool test = g_testEvery > 0 || (g_testEvery < 0 && f->subType == kWarrior);
  float secs = test ? std::fabs(g_testEvery) : f->seconds[level], dist = test ? 0 : f->dist[level];
  if (secs <= 0) return false;  // the Warrior
  if (g_timer.who != Entity(Foe(m)) || g_timer.since > Now()) {
    g_timer = {Entity(Foe(m)), Now()};
    Log("shift: the %s changes in %.0f s, from %.0f m away", f->name, secs, dist);
  }
  int st = State(Foe(m));
  // Between the end of a clash attack and the stun PC's enemy is in his normal state for a frame; the TU goes straight from one to the other.
  if (Now() - g_timer.since < secs || (st != 6 && st != 7) || ClashAttackRuns() || Dist(m) < dist) return false;
  if (!Busy(m)) {
    g_timer = {};
    ShapeShiftRequest(false);
  }
  return true;
}
uint8_t __fastcall StepHook(uint8_t* goal, void*) {
  uint8_t* m = DuelMgr();
  if (ShiftArena(m) && TheEnemy(m, goal) && TimedShift(m, goal)) return 1;
  return g_step(goal);
}

// The distance the enemy keeps (0x7E3D20, TU 826F1D68). Once the Hunter's change is due he backs off to that of attitude 2 at any attitude, or he
// would hardly ever be far enough away to change.
typedef float(__thiscall* DistanceFn)(uint8_t* goal, uint8_t plain);
DistanceFn g_distance;
float __fastcall DistanceHook(uint8_t* goal, void*, uint8_t plain) {
  uint8_t* m = DuelMgr();
  if (plain || !goal[0x420] || !ShiftArena(m) || !TheEnemy(m, goal)) return g_distance(goal, plain);
  const Form* f = FormOf(m);
  int level = *(int*)(m + 0x880);
  if (!f || level < 0 || level > 4 || f->seconds[level] <= 0 || g_timer.who != Entity(Foe(m)) || Now() - g_timer.since < f->seconds[level])
    return g_distance(goal, plain);
  float d = *(float*)(*(uint8_t**)(goal + 0x18) + 0x134 + 0x88 * level);
  static const void* told;
  if (told != g_timer.who)
    Log("shift: due, the %s backs off to %.1f m (without it %.1f m), now %.1f m", f->name, d, g_distance(goal, plain), Dist(m));
  told = g_timer.who;
  return d;
}

// Fight state: true = the fight is over (0x7D5690, TU 826DBB98), also when there is no enemy; not while a new one is on its way.
typedef uint8_t(__thiscall* OverFn)(uint8_t* m);
OverFn g_over;
uint8_t __fastcall OverHook(uint8_t* m, void*) {
  uint8_t r = g_over(m);
  if (!r || !ShapeShiftSpawning()) return r;
  return !*(void**)(m + 0x284) && Prince(m)[0x25a] ? r : 0;
}

// Part of the manager's update that reads the enemy's goal without asking whether there is an enemy (0x7CD080).
typedef void(__thiscall* PaceFn)(uint8_t* m);
PaceFn g_pace;
void __fastcall PaceHook(uint8_t* m, void*) {
  if (Entity(Foe(m))) g_pace(m);
}

// The enemy's health bar (0x7D1380, TU 826D50E0; the result is its visibility). It stays as it is while a new enemy is on its way.
typedef uint8_t(__thiscall* BarFn)(uint8_t* self, void* arg);
BarFn g_bar;
uint8_t __fastcall BarHook(uint8_t* self, void*, void* arg) {
  uint8_t* m = DuelMgr();
  if (!m || !ShapeShiftSpawning() || *(int*)(m + 0x34) != 0 || (m[0x784] & 1) || !*(void**)(self + 0x54) || !self[0x52])
    return g_bar(self, arg);
  auto* menu = Entity(self + 0xc);                  // the same handle layout
  if (menu && menu[0xc1]) return g_bar(self, arg);  // has to be hidden now
  static double last;
  if (Now() - last > 5 || Now() < last) Log("shift: the health bar stays (%u%%)", self[0x50]);
  last = Now();
  return 1;
}

// Turns a fighter to his opponent (0x7E0020, TU 826ED480).
typedef void(__thiscall* FaceFn)(uint8_t* self);
FaceFn g_face;
void __fastcall FaceHook(uint8_t* self, void*) {
  if (!g_afterLedge) g_face(self);
}
// A fighter enters state 5 (0x8134D0, TU 8272D388). A turn to his opponent can be put off until his next state (+0x2d0); the other states make up
// for it when they start, this one only does in the TU.
typedef void(__thiscall* EnterFn)(uint8_t* self);
EnterFn g_enter5;
void __fastcall Enter5Hook(uint8_t* self, void*) {
  g_enter5(self);
  if (!EpilogueActive()) return;
  static bool told;
  if (!told || self[0x2d0]) Log("duel: state 5 starts%s", self[0x2d0] ? ", with the turn that was put off" : "");
  told = true;
  if (self[0x2d0]) FaceHook(self, nullptr);
  self[0x2d0] = 0;
}

}  // namespace

// The enemy's goal got an event. 27 (RestartAfterPlayerDeath): Elika has saved the Prince; the Hunter becomes the Warrior again.
void ShapeShiftOnEvent(uint8_t* goal, int type) {
  uint8_t* m = DuelMgr();
  if (type != 27 || !g_step || !ShiftArena(m) || !TheEnemy(m, goal)) return;
  const Form* f = FormOf(m);
  if (!f || f->subType == kWarrior || g.obj) return;
  Log("shift: the Prince was saved");
  g_timer = {Entity(Foe(m)), Now()};
  ShapeShiftRequest(false);
}

void ShapeShiftForgetFight() {
  g_newcomer = nullptr;
  g_timer = {};
}
bool ShapeShiftSpawning() { return g.obj && (g.step == kGone || g.step == kLoading); }
bool ShapeShiftHappened(const void* entity) { return entity && entity == g_newcomer; }

bool ShapeShiftAfterLedge() {
  uint8_t* m = DuelMgr();
  if (!g_step || !ShiftArena(m) || g.obj) return false;
  const Form* f = FormOf(m);
  return f && f->subType == kWarrior;
}

void ShapeShiftRequest(bool afterLedge) {
  uint8_t* m = DuelMgr();
  g_afterLedge = afterLedge;
  KeepDuel(m, true);
  if (((uint32_t(__thiscall*)(uint8_t*, int))Sym("DuelMgr_StartInteraction"))(m, kShapeShift) & 0xff) return;
  Log("shift: refused");
  KeepDuel(m, false);
  g_afterLedge = false;
}

uint8_t* ShapeShiftSetup(uint8_t* o) {
  if (!o) return nullptr;
  if (!g_vtable[0]) {
    memcpy(g_vtable, *(void**)o, sizeof g_vtable);
    g_vtable[1] = (void*)&Init;
    g_vtable[4] = (void*)&CanEnter;
    g_vtable[5] = (void*)&Enter;
    g_vtable[6] = (void*)&CanLeave;
    g_vtable[7] = (void*)&Leave;
  }
  *(void***)o = g_vtable;
  return o;
}

void ShapeShiftTick() {
  uint8_t* m = DuelMgr();
  if (!m) {
    g = {};
    g_afterLedge = false;
    return;
  }
  if (!g.obj) return;
  if (*(uint8_t**)(m + 0x774) != g.obj && *(uint8_t**)(m + 0x778) != g.obj) {
    Log("shift: dropped by the duel manager");
    if (ShapeShiftSpawning()) GiveBackWait(Foe(m));
    else KeepDuel(m, false);
    Release(m);
    g = {};
    g_afterLedge = false;
    return;
  }
  Run(m);
}

void InstallShapeShiftHooks() {
  char v[16];
  if (GetEnvironmentVariableA("UNSEALED_TEST_SHIFT", v, sizeof v)) g_testEvery = (float)atof(v);
  static const uint8_t kEvent[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  bool events = InstallDuelEventHooks();
  g_face = (FaceFn)Detour(Sym("DuelFighter_FaceOpponent"), (void*)&FaceHook, sizeof kEvent, kEvent);
  static const uint8_t kEnter5[] = {0x56, 0x8B, 0xF1, 0x8B, 0x86, 0x8C, 0x00, 0x00, 0x00};  // push esi; mov esi, ecx; mov eax, [esi+0x8c]
  g_enter5 = (EnterFn)Detour(Sym("DuelFighter_EnterState5"), (void*)&Enter5Hook, sizeof kEnter5, kEnter5);
  static const uint8_t kOver[] = {0x83, 0xEC, 0x0C, 0xF6, 0x81, 0x84, 0x07, 0x00, 0x00, 0x01};  // sub esp, 0xc; test byte [ecx+0x784], 1
  g_over = (OverFn)Detour(Sym("DuelMgr_FightOver"), (void*)&OverHook, sizeof kOver, kOver);
  static const uint8_t kBar[] = {0x83, 0xEC, 0x0C, 0x56, 0x8B, 0xF1};  // sub esp, 0xc; push esi; mov esi, ecx
  g_bar = (BarFn)Detour(Sym("EnemyBar_Update"), (void*)&BarHook, sizeof kBar, kBar);
  static const uint8_t kStep[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x14};  // push esi; mov esi, ecx; mov eax, [esi+0x14]
  static const uint8_t kPace[] = {0x83, 0xEC, 0x10, 0x55, 0x8B, 0xE9};  // sub esp, 0x10; push ebp; mov ebp, ecx
  g_pace = (PaceFn)Detour(Sym("DuelMgr_EnemyPace"), (void*)&PaceHook, sizeof kPace, kPace);
  static const uint8_t kDistance[] = {0x80, 0x7C, 0x24, 0x04, 0x00};  // cmp byte [esp+4], 0
  g_distance = (DistanceFn)Detour(Sym("DuelGoal_FightDistance"), (void*)&DistanceHook, sizeof kDistance, kDistance);
  g_step = events && g_over && g_pace ? (StepFn)Detour(Sym("DuelGoal_AfterShiftStep"), (void*)&StepHook, sizeof kStep, kStep) : nullptr;
  Log("shape-shift hooks: %s", g_step && g_face && g_enter5 && g_distance ? "ok" : "FAIL");
}
