// Sprint clash (TU CGST_ComplexCharge_*): the Prince or the enemy sprints at the other and the swords clash; the enemy's "Clash"
// complex attack (quick-time event) follows. New in the title update (interaction type 0x10, vtable 8205E640).
// Interactions of the duel manager (+0x778 pending, +0x774 active): vtable slots 0 destroy, 1 Init(mgr), 2 GetFSM, 3 BuildFSM, 4 CanEnter,
// 5 Enter, 6 CanLeave, 7 Leave. The disc's factory only knows types 1, 2 and 4; for type 0x10 it gets an object of type 4 (0x24 bytes, no
// state machine, trivial destructor) with its own vtable here, and the states run from ClashTick. Notes: notes/clash.md.
// Actor (mgr +0x40 Prince, +0x2a0 enemy): +0 entity handle, +0x240 action player, +0x244 interface, +0x250 attack selector, +0x25a valid.
#include "clash.h"
#include "actions.h"
#include "dlcworld.h"
#include "duel.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int kCharge = 0x10;
constexpr float kContactDist = 6.25f;  // ChargeAction params, the same in all five packs: distance of the contact
constexpr float kTapTime = 0.25f;      // the Prince stops when the button is not pressed again within this time
constexpr float kSlowDist = 3.0f;      // slow motion when the Prince's sprint begins less than this before the contact distance
constexpr float kSlowTime = 1.5f;

// ChargeAction of the DuelPackAddons (action ids) and the AI settings of the DLCBehaviorAddons (GoDuelDataAddon).
// Sprint when farther than dist; a wish to do so comes with `chance` every `delay` seconds, with `guard` when the Prince's guard runs out and
// with `close` when the enemy ends his keeping the distance.
struct Settings { float dist, delay, chance, guard, close; };
struct Enemy {
  int subType;
  const char* name;
  uint32_t start, react, stopped, sprint, reactLoop, stunLoop, stunned;
  uint32_t princeAttacks, enemyAttacks;  // DuelComplexAttackData used at the contact
  float stunTime;                        // at least; the end action (stunned) included
  Settings ai[4];                        // by difficulty (duel manager +0x880, 1..4)
};
const Enemy kEnemies[] = {
    {7, "Hunter", 0xb7394052, 0xb739404f, 0xb7394062, 0xb7394055, 0xb7394050, 0xeb00022a, 0xeb00022b, 0xbf42dcd9, 0xbf42dcda, .5f,
     {{6, 4, .25f, 0, 1}, {6, 3, .5f, 0, 1}, {6, 3, 1, 0, 1}, {6, 5, 1, 0, 1}}},
    {9, "BigDefense", 0xb739406a, 0xb7394070, 0xb739407c, 0xb739406c, 0xb7394072, 0xeb000228, 0xeb000234, 0xbf42dcdb, 0xbf42dcdc, 1,
     {{6, 6, 1, .25f, .25f}, {6, 6, 1, .25f, .25f}, {6, 8, 1, .5f, .5f}, {6, 10, 1, .5f, .5f}}},
    {0xd, "King", 0xb7394039, 0xb739403f, 0xb739402f, 0xb739403b, 0xb7394040, 0xb7394041, 0xb7394042, 0xbf42dcdd, 0xbf42dcde, .5f,
     {{5, 20, .25f, .25f, .25f}, {6, 8, .25f, .25f, .25f}, {6, 2.5f, .5f, .5f, .5f}, {6, 2, 1, .5f, .5f}}},
    {8, "MonsterX", 0xb739407e, 0xb7394084, 0xb7394087, 0xb7394080, 0xb7394086, 0xeb00023e, 0xeb00023f, 0xbf42dcdf, 0xea3b0089, 1,
     {{5, 2, 1, .25f, .25f}, {5, 1, 1, .5f, .5f}, {5, 1, 1, .5f, .5f}, {5, 1, 1, .75f, .75f}}},
};
// Prince: start actions by movement direction (0 none, 1..3).
const uint32_t kPrinceStart[4] = {0xb7394008, 0xb7394007, 0xb739400a, 0xb7394009};
const float kStartTime[4] = {0.267f, 0.267f, 0.4f, 0.4f};  // the sprint begins after this much of the start action
constexpr uint32_t kPrinceReact = 0xb7394014, kPrinceSprint = 0xb7394010, kPrinceReactLoop = 0xb7394015;
const uint32_t kPrinceStop[2] = {0xb739400c, 0xb739400b};  // [the sprint cycle was in its first half]

uint8_t* DuelMgr() { return *(uint8_t**)Sym("g_DuelMgrPtr"); }
uint8_t* Prince(uint8_t* m) { return m + 0x40; }
uint8_t* Foe(uint8_t* m) { return m + 0x2a0; }
uint8_t* Sidekick(uint8_t* m) { return m + 0x500; }
uint8_t* Entity(const uint8_t* actor) {
  auto* h = *(uint32_t* const*)actor;
  return h && (h[2] & 0x10000000) ? (uint8_t*)h[0] : nullptr;
}
bool Usable(const uint8_t* a) {
  return Entity(a) && a[0x25a] && *(void* const*)(a + 0x240) && *(void* const*)(a + 0x244) && *(void* const*)(a + 0x248) &&
         *(void* const*)(a + 0x250);
}
float Dist(uint8_t* m) {
  auto *a = (float*)(Entity(Prince(m)) + 0x40), *b = (float*)(Entity(Foe(m)) + 0x40);
  float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return sqrtf(x * x + y * y + z * z);
}
// The interface's virtual functions (offset = PC slot).
template <class... A> uint32_t Call(const uint8_t* actor, int slot, A... args) {
  void* i = *(void* const*)(actor + 0x244);
  return ((uint32_t(__thiscall*)(void*, A...))(*(void***)i)[slot / 4])(i, args...);
}
bool Guarding(const uint8_t* a) { return Call(a, 0x18c) & 0xff; }
int Direction(const uint8_t* a) { return (int)Call(a, 0x1e4); }
int State(const uint8_t* a) { return *(int*)(*(uint8_t* const*)(a + 0x244) + 0x24); }

// again: start over although this action is the current one (without it a finished action stays finished).
void Play(const uint8_t* actor, uint32_t action, bool again = false) {
  ((void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t, uint32_t))Sym("Action_Play"))(*(void* const*)(actor + 0x240), action, again, 0,
                                                                                          0xffffffff);
}
bool Done(const uint8_t* actor) {
  return ((uint8_t(__thiscall*)(void*, int, int))Sym("Action_IsDone"))(*(void* const*)(actor + 0x240), 0, 1);
}
// Only valid while an action runs (Done() false).
float Time(const uint8_t* actor) { return ((float(__thiscall*)(void*, int))Sym("Action_Time"))(*(void* const*)(actor + 0x240), 0); }
float Ratio(const uint8_t* actor) { return ((float(__thiscall*)(void*, int))Sym("Action_Ratio"))(*(void* const*)(actor + 0x240), 0); }

float Length(const uint8_t* actor, uint32_t action) {
  auto* kit = *(uint8_t* const*)(actor + 0x240);
  void* a = ((void*(__thiscall*)(void*, uint32_t))Sym("ActionKit_FindAction"))(kit, action);
  return a ? ((float(__thiscall*)(void*, void*, int))Sym("Action_Length"))(a, kit + 0x3c, 0) : 0;
}

uint32_t Current(const uint8_t* actor) {
  auto* a = ((uint8_t*(__thiscall*)(void*, int, int))Sym("Action_Current"))(*(void* const*)(actor + 0x240), 0, 0);
  return a ? *(uint32_t*)(a + 8) : 0;
}

double Now() { return *(uint64_t*)Sym("g_GameClock") / 30000.0; }  // game time, stands still in the pause menu

// Test only, REPOP_TEST_CLASH=letters, one for each charge, then from the start again, at most one charge in 10 s: p = the Prince charges
// on his own and taps, s = he charges but does not tap, e = the enemy charges, k = nothing (one charge with real keys),
// n = no test, the normal game; g = n, and the Prince guards for 2 s until the guard runs out, again and again; w = p, and the right button of the quick-time event is pressed for him. REPOP_TEST_CLASHMAX=metres: only from nearer than this.
char g_tests[16];
int g_testAt;
float g_testMax = 1000;
char TestMode() {
  char c = g_tests[0] ? g_tests[g_testAt % strlen(g_tests)] : 0;
  return c == 'n' || c == 'g' ? 0 : c;
}
bool TestCharge(float dist) {
  static double next;
  if (Now() < next || dist < 7 || dist > g_testMax) return false;
  next = Now() + 10;
  return true;
}

typedef uint32_t(__thiscall* InputFn)(void* device, int button, int context);
InputFn g_pressed;
bool g_answer;       // test w: the quick-time event is waiting
int g_answerButton;
uint32_t __fastcall PressedHook(void* device, void*, int button, int context) {
  return g_answer && button == g_answerButton ? 1 : g_pressed(device, button, context);
}

bool ButtonPressed() {  // button A (Space, jump), first frame; every input device
  for (int i = 0; i < 4; i++) {
    int32_t dev[5] = {0, 0, 0, 0, i};
    if (((uint32_t(__thiscall*)(void*, int, int))Sym("Input_Pressed"))(dev, 0, 0) & 0xff) return true;
  }
  return false;
}

const Enemy* EnemyOf(uint8_t* m) {
  int t = *(int*)(Entity(Foe(m)) + 0xc4 + 8);
  t = t >= 0xf && t <= 0x11 ? 8 : t == 0x12 ? 0xd : t;
  for (const Enemy& e : kEnemies)
    if (e.subType == t) return &e;
  return nullptr;
}

// ---- camera, button prompt and slow motion ----
// CGST_* states: the camera zones of all DLC arenas have rules for the charge states ("Player Sprint", "Enemy Sprint", "BD Sprint",
// "HU Sprint"), the DLC's audio and effect rules use them too. The engine's own setter (0x6BBF90) looks every id up in its state tree,
// which ends at 0x136 on PC; GameState_Set is the part after that lookup and takes any id.
constexpr int kFight = 0x96, kInstigator = 0x137, kDefender = 0x138, kStateStart = 0x139, kStateStop = 0x13a, kStateSprint = 0x13b, kStunned = 0x13c;
void SetState(const uint8_t* actor, int role, int step = -1) {
  void* mgr = *(void**)Sym("g_StateMgrPtr");
  uint8_t* e = Entity(actor);
  if (!mgr || !e) return;
  uint32_t path[6];  // the engine's: vtable, array {int* ids, count}, storage
  ((void(__thiscall*)(void*))Sym("StatePath_Ctor"))(path);
  int* ids = (int*)path[1];
  ids[0] = kFight; ids[1] = role; ids[2] = step;
  ((void(__thiscall*)(void*, void*, void*))Sym("GameState_Set"))(mgr, e + 0xc4, path);
  ((void(__thiscall*)(void*))Sym("StatePath_Dtor"))(path);
}
// The prompt of the quick-time events. It belongs to the duel manager's listeners, so it needs no menu of its own.
bool g_prompt;
void ShowPrompt(uint8_t* m) {
  ((void(__thiscall*)(void*, int, int))Sym("Prompt_Show"))(m + 0xc, 1, 0);  // 1 = tap repeatedly, button 0 = A / jump
  g_prompt = true;
  Log("clash: prompt shown");
}
void HidePrompt(uint8_t* m, bool success) {
  if (!g_prompt) return;
  g_prompt = false;
  ((void(__thiscall*)(void*, int))Sym("Prompt_Hide"))(m + 0x20, success);
  Log("clash: prompt hidden (%s)", success ? "success" : "failed");
}
// The prompt reacts to each tap: field of the Prince's state context (index 0), as in the ledge struggle (0x6BCE40).
void PromptPressed(bool pressed) {
  auto* mgr = *(uint8_t**)Sym("g_StateMgrPtr");
  uint8_t* ctx = mgr && *(uint8_t***)(mgr + 0x108) ? **(uint8_t***)(mgr + 0x108) : nullptr;
  if (ctx) *(int*)(ctx + 0x14) = pressed;
}
bool g_slow;
double g_slowGame;  // when it began: game time (s), real time (ms)
ULONGLONG g_slowReal;
void StartSlowMotion(float speed) {
  constexpr float kFrame = 1 / 30.0f;
  void* t = *(void**)Sym("g_TimeMgrPtr");
  if (!t) return;
  // (speed, fade in, hold, fade out)
  ((void(__thiscall*)(void*, float, float, float, float))Sym("SlowMotion_Start"))(t, speed, 0, (kSlowTime - kFrame) / speed + kFrame, 0);
  g_slow = true;
  g_slowGame = Now();
  g_slowReal = GetTickCount64();
  Log("clash: slow motion, speed %.2f", speed);
}
void StopSlowMotion() {
  if (!g_slow) return;
  g_slow = false;
  if (void* t = *(void**)Sym("g_TimeMgrPtr")) ((void(__thiscall*)(void*))Sym("SlowMotion_Stop"))(t);
  Log("clash: slow motion ended, %.0f ms of the game in %d ms", (Now() - g_slowGame) * 1000, (int)(GetTickCount64() - g_slowReal));
}

enum Step { kNone, kWaiting, kStart, kSprint, kStop, kOver };
struct {
  uint8_t* obj;  // the interaction, owned by the duel manager
  Step step;
  bool byPrince, half;
  const Enemy* enemy;
  int dir;
  double tapEnd, begun;
} g;
struct { const Enemy* enemy; int result; } g_after;  // the clash attack that follows a contact
bool g_byPrince;  // who asked (Init reads it)
uint8_t* Attacker(uint8_t* m) { return g.byPrince ? Prince(m) : Foe(m); }
uint8_t* Defender(uint8_t* m) { return g.byPrince ? Foe(m) : Prince(m); }
void Go(Step s) {
  static const char* const names[] = {"none", "waiting", "start", "sprint", "stop", "over"};
  Log("clash: %s", names[s]);
  g.step = s;
}
void SetStates(uint8_t* m, int step) {
  SetState(Attacker(m), kInstigator, step);
  SetState(Defender(m), kDefender, step);
}
// While the interaction runs, Elika stays out of the fight (TU 827E86B8) and the two fighters stand still and pass through characters
// (collision layer 0x14; TU 827E88F8, undone in 827E89B0), as in the ledge struggle (PC 0x6BC200).
struct { uint8_t *sidekick, *bodies[2]; } g_held;
uint8_t* Body(void* entity) { return ((uint8_t*(__thiscall*)(void*))Sym("Entity_Body"))(entity); }
void SidekickOut(uint8_t* m, bool out) {
  ((void(__thiscall*)(void*, void*, int))Sym("DuelMgr_SetSidekickOut"))(m, g_held.sidekick, out);
  Log("clash: Elika %s", out ? "stays out" : "is back");
}
void HoldFighters(uint8_t* m) {
  uint8_t* actors[2] = {Attacker(m), Defender(m)};
  for (int i = 0; i < 2; i++) {
    uint8_t* b = Body(Entity(actors[i]));
    memset(b + 0x590, 0, 16);  // velocity
    ((void(__thiscall*)(void*, int))Sym("Body_PushLayer"))(b + 0x74, 0x14);
    b[0x5d0] = 1;
    g_held.bodies[i] = Entity(actors[i]);
  }
}
void Release(uint8_t* m) {
  for (uint8_t*& e : g_held.bodies) {
    if (e && (e == Entity(Prince(m)) || e == Entity(Foe(m)))) {
      uint8_t* b = Body(e);
      uint8_t* c = b + 0x74;
      b[0x5d0] = 1;
      if (int n = *(int*)(c + 0x18)) {
        int last = (*(int**)(c + 0x1c))[n - 1];
        *(int*)(c + 0x18) = n - 1;
        if ((*(int*)c & 0x3f) != last) ((void(__thiscall*)(void*, int))Sym("Body_SetLayer"))(c, last);
      }
    }
    e = nullptr;
  }
  if (g_held.sidekick && g_held.sidekick == Entity(Sidekick(m))) SidekickOut(m, false);
  g_held.sidekick = nullptr;
}
// Also when the charge is broken off from outside (death, loading): nothing may stay behind.
void EndEffects(uint8_t* m, bool success) {
  if (m) HidePrompt(m, success);
  StopSlowMotion();
}

// ---- the interaction's virtual functions ----
uint8_t __fastcall Init(uint8_t* self, void*, uint8_t* m) {
  *(uint8_t**)(self + 4) = m;
  if (!Usable(Prince(m)) || !Usable(Foe(m))) return 0;
  const Enemy* e = EnemyOf(m);
  if (!e) return 0;
  g = {};
  g.obj = self;
  g.byPrince = g_byPrince;
  g.enemy = e;
  g.begun = Now();
  typedef void(__thiscall * SendFn)(uint8_t*, int, void*, float, int);
  ((SendFn)Sym("DuelMgr_SendEvent"))(m, 0x24, Entity(Attacker(m)), 0, 0);
  ((SendFn)Sym("DuelMgr_SendEvent"))(m, 0x24, Entity(Defender(m)), 0, 0);
  Log("clash: %s charges %s (distance %.1f, states %d %d)", g.byPrince ? "the Prince" : e->name, g.byPrince ? e->name : "the Prince", Dist(m),
      State(Prince(m)), State(Foe(m)));
  if (Entity(Sidekick(m)) && Sidekick(m)[0x25a]) {
    g_held.sidekick = Entity(Sidekick(m));
    SidekickOut(m, true);
  }
  Go(kWaiting);
  return 1;
}
uint8_t __fastcall CanEnter(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  return (Call(Attacker(m), 0x88, kCharge) & 0xff) && (Call(Defender(m), 0x88, kCharge) & 0xff) ? 1 : 0;
}

// The enemy lost the clash attack: it is stunned for a moment (TU: event 9 sets a flag of its goal, new state 0x19, 8272BD60). PC has
// no such state; interface slot 0x12c plays a given action in a state of its own (23). The AI asks for the next attack in the frame in
// which the lost one ends, so the stun takes the place of that attack: slot 0x4c (attack; called at 81EA66), replaced in the
// vtable.
typedef void(__thiscall* AttackFn)(uint8_t* iface, uint32_t arg);
AttackFn g_attack;
bool Stun(uint8_t* m) {
  const Enemy* e = g_after.enemy;
  if (!e || g_after.result != 2 || !(Call(Foe(m), 0x128) & 0xff)) return false;
  g_after.enemy = nullptr;
  // The TU plays the loop, again until stunTime minus the end action is over, then the end action. The state takes three actions: when the
  // first is done the second starts, then the third; it ends with the third.
  float hold = e->stunTime - Length(Foe(m), e->stunned), loop = Length(Foe(m), e->stunLoop);
  Log("clash: the Prince won, the enemy is stunned (loop %.2f s, at least %.2f s of it)", loop, hold);
  if (hold > 0) Call(Foe(m), 0x12c, e->stunLoop, loop < hold ? e->stunLoop : e->stunned, e->stunned);
  else Call(Foe(m), 0x12c, e->stunned, 0, 0);
  SetState(Foe(m), kStunned);
  return true;
}
void __fastcall AttackHook(uint8_t* iface, void*, uint32_t arg) {
  uint8_t* m = DuelMgr();
  if (g_after.enemy && m && Usable(Foe(m)) && *(uint8_t**)(Foe(m) + 0x244) == iface && g_after.enemy == EnemyOf(m) && Stun(m)) return;
  g_attack(iface, arg);
}
void HookAttack(uint8_t* m) {
  void** slot = *(void***)*(void**)(Foe(m) + 0x244) + 0x4c / 4;
  DWORD old;
  if (g_attack || !VirtualProtect(slot, 4, PAGE_READWRITE, &old)) return;
  g_attack = (AttackFn)*slot;
  *slot = (void*)&AttackHook;
  VirtualProtect(slot, 4, old, &old);
}

void Contact(uint8_t* m) {
  EndEffects(m, true);
  uint32_t id = g.byPrince ? g.enemy->princeAttacks : g.enemy->enemyAttacks;
  void* data = DuelObjById(id);
  Log("clash: contact at %.1f, attack %08x %s", Dist(m), id, data ? "found" : "NOT FOUND");
  if (data) {
    void* sel = *(void**)(Foe(m) + 0x250);
    ((void(__thiscall*)(void*, void*))(*(void***)sel)[2])(sel, data);
    Call(Attacker(m), 0, 2);
    Call(Defender(m), 0, 2);
    Attacker(m)[0x25f] = Defender(m)[0x25f] = 1;
    g_after = {g.enemy, 0};
    HookAttack(m);
  }
  g.obj[8] = 1;
  Go(kOver);
}

void __fastcall Enter(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  Call(Attacker(m), 0x8c);
  Call(Defender(m), 0x8c);
  HoldFighters(m);
  SetStates(m, kStateStart);
  if (Dist(m) < kContactDist) { Contact(m); return; }
  g.begun = Now();
  g.dir = g.byPrince ? Direction(Attacker(m)) & 3 : 0;
  Play(Attacker(m), g.byPrince ? kPrinceStart[g.dir] : g.enemy->start);
  Play(Defender(m), g.byPrince ? g.enemy->react : kPrinceReact);
  Go(kStart);
}
uint8_t __fastcall CanLeave(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  return self[8] && (Call(Attacker(m), 0x90) & 0xff) && (Call(Defender(m), 0x90) & 0xff) ? 1 : 0;
}
void __fastcall Leave(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  if (*(void**)(Foe(m) + 0x244)) Call(Foe(m), 0x94);
  if (*(void**)(Prince(m) + 0x244)) Call(Prince(m), 0x94);
  EndEffects(m, false);
  Release(m);
  Log("clash: left");
  g = {};
  g_testAt++;
}

void* g_vtable[10];
typedef uint8_t*(__cdecl* CreateFn)(int type);
CreateFn g_create;
uint8_t* __cdecl CreateHook(int type) {
  if (type != kCharge) return g_create(type);
  uint8_t* o = g_create(4);
  if (!o) return nullptr;
  if (!g_vtable[0]) {
    memcpy(g_vtable, *(void**)o, sizeof g_vtable);  // keeps 0 destroy, 2 GetFSM (null), 3 BuildFSM (empty)
    g_vtable[1] = (void*)&Init;
    g_vtable[4] = (void*)&CanEnter;
    g_vtable[5] = (void*)&Enter;
    g_vtable[6] = (void*)&CanLeave;
    g_vtable[7] = (void*)&Leave;
  }
  *(void***)o = g_vtable;
  return o;
}

// Fighter's state machine, start of a fight stance (0x7CEDF0, TU 826D1548): interface slot 0 leaves a value (+0x64 -> +0x38) that selects
// the first state (+0x6a8). The disc knows 0 (normal) and 1; the TU adds 2 = go on with the complex attack: the targets of the
// transitions with message 3 (the enemy attacks) and 0x11 (the Prince is attacked) of the normal state.
typedef void(__thiscall* StanceFn)(uint8_t* self);
StanceFn g_stance;
void __fastcall StanceHook(uint8_t* self, void*) {
  int next = *(int*)(*(uint8_t**)(self + 0x64) + 0x38);
  g_stance(self);
  if (next != 2) return;
  bool prince = *(uint8_t**)(self + 0x6c) == Entity(Prince(DuelMgr()));
  *(uint8_t**)(self + 0x6a8) = self + (prince ? 0x2808 : 0x1050);
  Log("clash: %s goes on with the complex attack", prince ? "the Prince" : "the enemy");
}

// Defence against an attack, in the duel pack at +0x1dc (0x7DF1B0). The Prince keeps his native DuelPack on PC, the TU replaces it with
// his addon, which knows the clash attacks. Without a defence the quick-time event crashes at its end.
typedef void*(__thiscall* FindDefenceFn)(uint8_t* list, void* attack);
FindDefenceFn g_findDefence;
void* __fastcall FindDefenceHook(uint8_t* list, void*, void* attack) {
  void* r = g_findDefence(list, attack);
  uint8_t* m = DuelMgr();
  if (r || !m || !EpilogueActive() || !*(uint8_t**)(Prince(m) + 0x248) || list != *(uint8_t**)(Prince(m) + 0x248) + 0x1dc) return r;
  auto* addon = (uint8_t*)DuelObjById(kPrinceDuelPackAddon);
  return addon ? g_findDefence(addon + 0x1dc, attack) : nullptr;
}

bool Busy(uint8_t* m) { return *(void**)(m + 0x774) || *(void**)(m + 0x778); }
void Request(uint8_t* m, bool byPrince) {
  g_byPrince = byPrince;
  if (!(((uint32_t(__thiscall*)(uint8_t*, int))Sym("DuelMgr_StartInteraction"))(m, kCharge) & 0xff)) Log("clash: refused");
}

// The enemy won the clash attack: he goes on at once with a new attack chain, from its second attack (TU: event 0x47 WonClash, 82744598).
// Goal: +0x3c chain {+0x10 attacks, +0x14 count}, +0x3b0 index in it, +0x5f8 selector.
uint8_t* g_goal;  // the enemy's goal, seen in its last update
bool EnemyWon(uint8_t* m) {
  int r = *(int*)(*(uint8_t**)(Foe(m) + 0x244) + 0x26c);
  if (!g_after.enemy || State(Foe(m)) == 4 || (g_after.result ? g_after.result : r) != 1) return false;
  g_after.enemy = nullptr;
  uint8_t* goal = g_goal;
  if (!goal || *(uint8_t**)(goal + 0x14) != Entity(Foe(m)) || !*(void**)(goal + 0x5f8)) { Log("clash: the enemy won, no goal"); return true; }
  ((void(__thiscall*)(void*))Sym("DuelGoal_ResetChain"))(goal);
  goal[0x421] = goal[0x422] = 0;
  Call(Foe(m), 8, 0, 0);
  goal[0x480] = 0;
  goal[0x440] = 1;
  typedef uint8_t*(__thiscall * ChainFn)(void*, int);
  uint8_t* chain = ((ChainFn)Sym("DuelGoal_RandomChain"))(goal, 1);
  if (!chain) chain = ((ChainFn)Sym("DuelGoal_FallbackChain"))(goal, 1);
  int count = chain ? *(int*)(chain + 0x14) & 0x3fff : 0;
  Log("clash: the enemy won, new chain of %d attacks", count);
  if (count < 2) return true;  // the next attack picks a chain as usual
  *(uint8_t**)(goal + 0x3c) = chain;
  *(int*)(goal + 0x3b0) = 1;
  ((uint8_t(__thiscall*)(void*, int))Sym("DuelGoal_PrepareAttack"))(goal, 1);
  void* sel = *(void**)(goal + 0x5f8);
  ((void(__thiscall*)(void*, void*))(*(void***)sel)[2])(sel, (*(void***)(chain + 0x10))[1]);
  return true;
}

// Follows the clash attack to its end.
void AfterContact(uint8_t* m) {
  int st = State(Foe(m)), r = *(int*)(*(uint8_t**)(Foe(m) + 0x244) + 0x26c);
  if (g_pressed) {
    static double since;
    if (State(Prince(m)) != 5) since = 0; else if (!since) since = Now();
    int b = *(int*)(*(uint8_t**)(Prince(m) + 0x244) - 0x68 + 0x390);
    if (b != g_answerButton) Log("test: quick-time event button %d", b);
    g_answerButton = b;
    g_answer = since && Now() - since > 0.45 && strchr(g_tests, 'w');
  }
  static double ended;
  if (st == 4) {  // the attack is going on: 1 = the enemy has won, 2 = lost
    if (r == 1 || r == 2) g_after.result = r;
    ended = Now();
    return;
  }
  g_answer = false;
  if (Stun(m) || EnemyWon(m)) return;
  if (g_after.result == 2 && st != 6 && st != 7 && Now() - ended < 3) return;  // still thrown back
  g_after.enemy = nullptr;
  Log("clash: result %d (1 = the enemy won, 2 = the Prince won), enemy state %d", g_after.result, st);
}

// ---- states (TU 827FCE98, 827FD638, 827EDDB0) ----
void Run(uint8_t* m) {
  uint8_t *a = Attacker(m), *d = Defender(m);
  double now = Now();
  bool pressed = ButtonPressed() || TestMode() == 'p' || TestMode() == 'w';
  switch (g.step) {
    case kStart:
      if (Dist(m) < kContactDist) { Contact(m); return; }
      if (!Done(a) && !(g.byPrince && Time(a) > kStartTime[g.dir])) return;
      SetStates(m, kStateSprint);
      Play(a, g.byPrince ? kPrinceSprint : g.enemy->sprint);
      g.tapEnd = now + kTapTime;
      Go(kSprint);
      if (g.byPrince) {  // TU 827FD370
        float left = (Dist(m) - kContactDist) / kSlowDist;
        if (left <= 0.3f) { Contact(m); return; }
        if (left < 1) StartSlowMotion(left);
        ShowPrompt(m);
      }
      return;
    case kSprint:
      if (Dist(m) < kContactDist) { Contact(m); return; }
      if (pressed) g.tapEnd = now + kTapTime;
      if (g.byPrince) PromptPressed(pressed);
      if (g.byPrince && now > g.tapEnd) {
        g.half = !Done(a) && Ratio(a) < 0.5f;
        EndEffects(m, false);
        SetStates(m, kStateStop);
        Play(a, kPrinceStop[g.half]);
        Play(d, g.enemy->stopped);
        Go(kStop);
        return;
      }
      if (Done(a)) Play(a, g.byPrince ? kPrinceSprint : g.enemy->sprint, true);
      if (Done(d)) Play(d, g.byPrince ? g.enemy->reactLoop : kPrinceReactLoop, true);
      if (now - g.begun > 12) {  // not in the TU: nobody gets closer (something is in the way)
        Log("clash: no contact, given up at %.1f", Dist(m));
        EndEffects(m, false);
        g.obj[8] = 1;
        Go(kOver);
      }
      return;
    case kStop:
      if (!Done(a) || !Done(d)) return;
      g.obj[8] = 1;
      Go(kOver);
      return;
    default: return;
  }
}

// The Prince: button A while his evade has only just begun, standing still (TU 827C1968, 826DDF20).
bool PrinceWants(uint8_t* m) {
  if (TestMode() && TestMode() != 'k') return TestMode() != 'e' && TestCharge(Dist(m));
  static bool wasPressed;
  static int lastState;
  uint8_t* p = Prince(m);
  int st = State(p);
  bool pressed = ButtonPressed(), tap = pressed && !wasPressed;  // the game reports a press for more than one of our ticks
  bool newState = st != lastState;
  wasPressed = pressed;
  lastState = st;
  if (!tap) return false;
  float dist = Dist(m);
  int dir = Direction(p);
  float t = st == 0x10 && !Done(p) ? Time(p) : -1;
  Log("clash: button: state %d, direction %d, time %.2f, distance %.1f, guard %d", st, dir, t, dist, Guarding(p));
  // The tap that starts the evade (time 0) is not the one that turns it into a sprint.
  return st == 0x10 && !newState && t > 0 && t < kStartTime[0] && !dir && !Guarding(p) && dist > kContactDist;
}

// The enemy charges from its attack goal (TU 82739E20, PC 0x81E7C0: called while the enemy is free to act, returns 1 when it starts an
// attack). The TU's additions run where the goal does not attack because the Prince is out of reach: the time between two attacks (+0x4f0)
// is over and the Prince can be attacked, but he is farther away than the attack's range. After `delay` seconds of that the enemy
// decides, with `chance` in every frame, to charge, and does so once the Prince is farther than `dist` with nothing in between. A new wait
// between attacks (826CB388) cancels the decision.
// Goal: +0x14 entity, +0x18 data (+0x14 range, +0x2c range of attack type 7), +0x4f0 timer {start, end, paused at}, +0x62c attack type.
struct {
  void *who, *arena;
  uint64_t cooldown;  // start of the goal's timer
  double next;        // 0 = not running
  bool wants;
} g_enemyAi;
const Settings& Level(uint8_t* m, const Enemy* e) {
  int level = *(int*)(m + 0x880);
  return e->ai[level < 1 ? 0 : level > 4 ? 3 : level - 1];
}

bool Blocked(uint8_t* m) {
  uint8_t *from = Entity(Foe(m)), *to = Entity(Prince(m));
  __declspec(align(16)) float pos[4], dir[4];
  __declspec(align(16)) uint8_t result[0x200];
  memcpy(pos, from + 0x40, sizeof pos);
  for (int i = 0; i < 4; i++) dir[i] = ((float*)(to + 0x40))[i] - pos[i];
  float len = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
  if (len < 0.0005f) return false;
  float radius = ((float(__thiscall*)(void*, void*))Sym("DuelMgr_BodyRadius"))(m, to);
  ((void(__thiscall*)(void*))Sym("RayResult_Ctor"))(result);
  bool hit = ((uint8_t(__thiscall*)(void*, void*, float*, float*, float, float, void*, int))Sym("DuelMgr_RayBlocked"))(
                 m, *(void**)(from + 0x74), pos, dir, len, radius, result, 0xe) != 0;
  ((void(__thiscall*)(void*))Sym("RayResult_Dtor"))(result);
  return hit;
}

bool Expired(const uint8_t* timer) {
  uint64_t now = *(uint64_t*)(timer + 0x10);
  return (now ? now : *(uint64_t*)Sym("g_GameClock")) >= *(uint64_t*)(timer + 8);
}

typedef uint8_t(__thiscall* TryAttackFn)(uint8_t* goal);
TryAttackFn g_tryAttack;
void EnemyCharge(uint8_t* m, uint8_t* goal) {
  const Enemy* e = EnemyOf(m);
  if (!e || g.obj || g_after.enemy || Busy(m)) return;
  auto& ai = g_enemyAi;
  uint8_t* timer = goal + 0x4f0;
  double now = Now();
  const Settings& s = Level(m, e);
  if (ai.who != Entity(Foe(m)) || ai.arena != *(void**)(m + 0x764) || now + s.delay < ai.next) {
    bool atOnce = DuelEventFlag(2);  // EnemySpawnEvent f2: the fight starts with a charge (event 0x48 with 0)
    if (atOnce) {
      *(uint64_t*)timer = *(uint64_t*)(timer + 8) = *(uint64_t*)Sym("g_GameClock");
      *(uint64_t*)(timer + 0x10) = 0;
    }
    ai = {Entity(Foe(m)), *(void**)(m + 0x764), *(uint64_t*)timer, 0, atOnce};
    Log("clash: %s, level %d, first charge %s", e->name, *(int*)(m + 0x880), atOnce ? "at once" : "later");
  }
  if (*(uint64_t*)timer != ai.cooldown) {
    ai.cooldown = *(uint64_t*)timer;
    ai.next = 0;
    ai.wants = false;
  }
  if (Call(Foe(m), 0xbc) & 0xff) return;  // attacking
  if (!Expired(timer) || !(((uint32_t(__thiscall*)(void*))Sym("DuelMgr_PrinceAttackable"))(m) & 0xff)) return;
  auto* data = *(uint8_t**)(goal + 0x18);
  float dist = Dist(m), range = *(float*)(data + (*(int*)(goal + 0x62c) == 7 ? 0x2c : 0x14));
  if (dist <= range) return;
  if (ai.wants && dist > s.dist && !Guarding(Foe(m))) {
    if (Blocked(m)) return;
    Log("clash: the enemy wants to charge (states %d %d, distance %.1f, range %.1f)", State(Prince(m)), State(Foe(m)), dist, range);
    ai.wants = false;
    ai.next = 0;
    Request(m, false);
  } else if (!ai.next) {
    ai.next = now + s.delay;
  } else if (now >= ai.next && rand() < s.chance * (RAND_MAX + 1.0f)) {
    ai.wants = true;
    ai.next = now + s.delay;
  }
}
bool OurGoal(uint8_t* m, uint8_t* goal) {
  return m && EpilogueActive() && *(int*)(m + 0x34) == 0 && Usable(Prince(m)) && Usable(Foe(m)) && *(uint8_t**)(goal + 0x14) == Entity(Foe(m)) &&
         EnemyOf(m);
}
// Something in the fight gives the enemy the wish to charge (TU: event 0x48 RequestClash, 827446DC).
void Wish(uint8_t* m, float Settings::*chance, const char* why) {
  auto& ai = g_enemyAi;
  if (TestMode() || !g_goal || !OurGoal(m, g_goal) || ai.who != Entity(Foe(m)) || ai.arena != *(void**)(m + 0x764)) return;
  const Settings& s = Level(m, EnemyOf(m));
  bool yes = rand() < s.*chance * (RAND_MAX + 1.0f);
  Log("clash: %s: the enemy %s to charge (chance %.2f)", why, yes ? "wants" : "does not want", s.*chance);
  if (!yes) return;
  ai.cooldown = *(uint64_t*)(g_goal + 0x4f0);
  ai.wants = true;
  ai.next = Now() + s.delay;
}
// The step of the goal before the attack (PC 0x7D33A0, TU 8270A648): true = no attack now. When it has just told both fighters to
// change over (0x7CD3D0), not while the enemy still does what it asked for (slot 0xd8), the TU sends a RequestClash.
typedef uint8_t(__thiscall* KeepDistanceFn)(uint8_t* goal);
KeepDistanceFn g_keepDistance;
uint8_t __fastcall KeepDistanceHook(uint8_t* goal, void*) {
  uint8_t* m = DuelMgr();
  bool ours = OurGoal(m, goal) && !(Call(Foe(m), 0xd8) & 0xff);
  uint8_t r = g_keepDistance(goal);
  if (r && ours) { g_goal = goal; Wish(m, &Settings::close, "distance"); }
  return r;
}
// Update of a fighter (0x825E50, TU 8273F5B0): the Prince has held his guard for too long and lets it go (timer +0xb0, flag +0xa8).
typedef void(__thiscall* FighterFn)(uint8_t* self);
FighterFn g_fighterUpdate;
void __fastcall FighterUpdateHook(uint8_t* self, void*) {
  bool out = self[0xa8] && Expired(self + 0xb0);
  g_fighterUpdate(self);
  uint8_t* m = DuelMgr();
  if (out && m && EpilogueActive() && Entity(Prince(m)) && *(uint8_t**)(self + 0x6c) == Entity(Prince(m))) Wish(m, &Settings::guard, "guard over");
}
// The next part of a complex attack (0x802DA0, TU 82720B20). A part with the flag +0x1c puts the enemy into his weak state (event 0x34), in the TU
// not in an arena with EnemySpawnEvent f4 (Ballroom 1 and 2).
FighterFn g_complexStep;
void __fastcall ComplexStepHook(uint8_t* self, void*) {
  uint8_t* m = DuelMgr();
  uint8_t* part = *(uint8_t**)(self + 0x370);
  bool skip = part && part[0x1c] && m && EpilogueActive() && Usable(Foe(m)) && EnemyOf(m) && DuelEventFlag(4);
  uint8_t old = skip ? part[0x1c] : 0;
  if (skip) { part[0x1c] = 0; Log("clash: no weak state in this arena"); }
  g_complexStep(self);
  if (skip) part[0x1c] = old;
}

uint8_t __fastcall TryAttackHook(uint8_t* goal, void*) {
  uint8_t* m = DuelMgr();
  bool ours = OurGoal(m, goal);
  if (ours) { g_goal = goal; EnemyWon(m); }
  if (TestMode()) ours = false;
  if (g_tryAttack(goal)) {
    if (ours) g_enemyAi.next = 0;
    return 1;
  }
  // The goal's own reasons to do nothing.
  if (ours && !(*(uint8_t**)(goal + 0x18))[0x370] && !Foe(m)[0x258] && *(void**)(goal + 0x5f8) && *(int*)(goal + 0x62c) != 0xa) EnemyCharge(m, goal);
  return 0;
}

}  // namespace

void ClashTick() {
  uint8_t* m = DuelMgr();
  if (!m) { EndEffects(nullptr, false); g_prompt = false; g_held = {}; g_goal = nullptr; }  // the prompt's listeners are gone with the manager
  if (!g_create || !g_stance || !g_findDefence || !g_tryAttack || !g_keepDistance || !g_fighterUpdate || !g_complexStep || !m) return;
  if (g.obj && *(uint8_t**)(m + 0x774) != g.obj && *(uint8_t**)(m + 0x778) != g.obj) {
    Log("clash: dropped by the duel manager");
    EndEffects(m, false);
    Release(m);
    g = {};
  }
  if (*(int*)(m + 0x34) != 0 || !EpilogueActive() || !Usable(Prince(m)) || !Usable(Foe(m))) {
    EndEffects(m, false);
    g_after.enemy = nullptr;
    return;
  }
  if (g_tests[0]) {
    static int lastPath[3][3];  // contexts: 0 Prince, 1 Elika, 2 enemy
    auto* mgr = *(uint8_t**)Sym("g_StateMgrPtr");
    for (int i = 0; mgr && i < 3; i++) {
      uint8_t* ctx = (*(uint8_t***)(mgr + 0x108))[i];
      int* ids = ctx ? *(int**)(ctx + 0x54) : nullptr;
      if (!ids || !memcmp(ids, lastPath[i], sizeof lastPath[i])) continue;
      memcpy(lastPath[i], ids, sizeof lastPath[i]);
      Log("test: state context %d: %x %x %x", i, ids[0], ids[1], ids[2]);
    }
    static uint32_t lastAction;
    uint32_t action = State(Foe(m)) == 23 ? Current(Foe(m)) : 0;
    if (action != lastAction) Log("test: enemy's stun action %08x (%.2f s)", action, action ? Length(Foe(m), action) : 0);
    lastAction = action;
    static int last[4];
    int st[4] = {State(Prince(m)), State(Foe(m)), Guarding(Prince(m)), Guarding(Foe(m))};
    if (memcmp(st, last, sizeof st)) Log("test: states Prince %d, enemy %d, guards %d %d, distance %.1f, interaction %d", st[0], st[1], st[2], st[3], Dist(m), *(int*)(m + 0x77c));
    memcpy(last, st, sizeof st);
  }
  static double guardSince;
  if (g_tests[0] && g_tests[g_testAt % strlen(g_tests)] == 'g' && State(Prince(m)) == 7) {
    auto* t = (uint64_t*)(*(uint8_t**)(Prince(m) + 0x244) + 0x48);  // {start, end, paused at}
    if (!Guarding(Prince(m))) {
      Call(Prince(m), 0x188, 1);
      guardSince = 0;
    } else if (!guardSince) {
      guardSince = Now();
      Log("test: the Prince guards, for at most %.1f s", (double)(int64_t)(t[1] - t[0]) / 30000.0);
    } else if (Now() - guardSince > 2) {
      t[1] = t[0];
      guardSince = 0;
      Log("test: the guard runs out now");
    }
  }
  if (g.obj) { Run(m); return; }
  if (g_after.enemy) {
    if (g_after.enemy == EnemyOf(m)) AfterContact(m); else g_after.enemy = nullptr;
    return;
  }
  g_answer = false;
  if (Busy(m)) return;
  const Enemy* e = EnemyOf(m);
  if (!e) return;
  if (PrinceWants(m)) Request(m, true);
  else if (TestMode() == 'e' && TestCharge(Dist(m))) Request(m, false);
}

bool ClashTestReady() {
  uint8_t* m = DuelMgr();
  if (!g_tests[0]) return true;
  if (!Usable(Prince(m)) || !Usable(Foe(m)) || g.obj || Busy(m)) return false;
  int p = State(Prince(m)), e = State(Foe(m));
  return p == 7 && (e == 6 || e == 7);
}

void InstallClashHooks() {
  if (GetEnvironmentVariableA("REPOP_TEST_CLASH", g_tests, sizeof g_tests) >= sizeof g_tests) g_tests[0] = 0;
  char max[16];
  if (GetEnvironmentVariableA("REPOP_TEST_CLASHMAX", max, sizeof max)) g_testMax = (float)atof(max);
  if (strchr(g_tests, 'w')) g_pressed = (InputFn)Detour(Sym("Input_Pressed"), (void*)&PressedHook, 5, nullptr);
  srand(GetTickCount());
  g_create = (CreateFn)Detour(Sym("DuelMgr_CreateInteraction"), (void*)&CreateHook, 7, nullptr);
  g_stance = (StanceFn)Detour(Sym("DuelBehavior_StanceEnter"), (void*)&StanceHook, 6, nullptr);
  g_findDefence = (FindDefenceFn)Detour(Sym("DuelPack_FindDefence"), (void*)&FindDefenceHook, 7, nullptr);
  static const uint8_t kGoal[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  g_tryAttack = (TryAttackFn)Detour(Sym("DuelGoal_TryAttack"), (void*)&TryAttackHook, sizeof kGoal, kGoal);
  static const uint8_t kKeep[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x18}, kFighter[] = {0x83, 0xEC, 0x4C, 0x56, 0x8B, 0xF1}, kPart[] = {0x53, 0x55, 0x56, 0x8B, 0xF1};
  g_keepDistance = (KeepDistanceFn)Detour(Sym("DuelGoal_KeepDistance"), (void*)&KeepDistanceHook, sizeof kKeep, kKeep);
  g_fighterUpdate = (FighterFn)Detour(Sym("DuelFighter_Update"), (void*)&FighterUpdateHook, sizeof kFighter, kFighter);
  g_complexStep = (FighterFn)Detour(Sym("DuelComplex_Step"), (void*)&ComplexStepHook, sizeof kPart, kPart);
  Log("clash hooks: %s", g_create && g_stance && g_findDefence && g_tryAttack && g_keepDistance && g_fighterUpdate && g_complexStep ? "ok" : "FAIL");
}
