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
struct Settings { float dist, delay, chance; };  // sprint when farther than dist, chance to do so every `delay` seconds
struct Enemy {
  int subType;
  const char* name;
  uint32_t start, react, stopped, sprint, reactLoop, stunned;
  uint32_t princeAttacks, enemyAttacks;  // DuelComplexAttackData used at the contact
  Settings ai[4];                        // by difficulty (duel manager +0x880, 1..4)
};
const Enemy kEnemies[] = {
    {7, "Hunter", 0xb7394052, 0xb739404f, 0xb7394062, 0xb7394055, 0xb7394050, 0xeb00022b, 0xbf42dcd9, 0xbf42dcda,
     {{6, 4, .25f}, {6, 3, .5f}, {6, 3, 1}, {6, 5, 1}}},
    {9, "BigDefense", 0xb739406a, 0xb7394070, 0xb739407c, 0xb739406c, 0xb7394072, 0xeb000234, 0xbf42dcdb, 0xbf42dcdc,
     {{6, 6, 1}, {6, 6, 1}, {6, 8, 1}, {6, 10, 1}}},
    {0xd, "King", 0xb7394039, 0xb739403f, 0xb739402f, 0xb739403b, 0xb7394040, 0xb7394042, 0xbf42dcdd, 0xbf42dcde,
     {{5, 20, .25f}, {6, 8, .25f}, {6, 2.5f, .5f}, {6, 2, 1}}},
    {8, "MonsterX", 0xb739407e, 0xb7394084, 0xb7394087, 0xb7394080, 0xb7394086, 0xeb00023f, 0xbf42dcdf, 0xea3b0089,
     {{5, 2, 1}, {5, 1, 1}, {5, 1, 1}, {5, 1, 1}}},
};
// Prince: start actions by movement direction (0 none, 1..3).
const uint32_t kPrinceStart[4] = {0xb7394008, 0xb7394007, 0xb739400a, 0xb7394009};
const float kStartTime[4] = {0.267f, 0.267f, 0.4f, 0.4f};  // the sprint begins after this much of the start action
constexpr uint32_t kPrinceReact = 0xb7394014, kPrinceSprint = 0xb7394010, kPrinceReactLoop = 0xb7394015;
const uint32_t kPrinceStop[2] = {0xb739400c, 0xb739400b};  // [the sprint cycle was in its first half]

uint8_t* DuelMgr() { return *(uint8_t**)Sym("g_DuelMgrPtr"); }
uint8_t* Prince(uint8_t* m) { return m + 0x40; }
uint8_t* Foe(uint8_t* m) { return m + 0x2a0; }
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

double Now() { return *(uint64_t*)Sym("g_GameClock") / 30000.0; }  // game time, stands still in the pause menu

// Test only, REPOP_TEST_CLASH=letters, one for each charge, then from the start again, at most one charge in 10 s: p = the Prince charges
// on his own and taps, s = he charges but does not tap, e = the enemy charges, k = nothing (one charge with real keys),
// n = no test, the normal game; w = p, and the right button of the quick-time event is pressed for him. REPOP_TEST_CLASHMAX=metres: only from nearer than this.
char g_tests[16];
int g_testAt;
float g_testMax = 1000;
char TestMode() {
  char c = g_tests[0] ? g_tests[g_testAt % strlen(g_tests)] : 0;
  return c == 'n' ? 0 : c;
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
constexpr int kFight = 0x96, kInstigator = 0x137, kDefender = 0x138, kStateStart = 0x139, kStateStop = 0x13a, kStateSprint = 0x13b;
void SetState(const uint8_t* actor, int role, int step) {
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
  Go(kWaiting);
  return 1;
}
uint8_t __fastcall CanEnter(uint8_t* self, void*) {
  uint8_t* m = *(uint8_t**)(self + 4);
  return (Call(Attacker(m), 0x88, kCharge) & 0xff) && (Call(Defender(m), 0x88, kCharge) & 0xff) ? 1 : 0;
}

// The enemy lost the clash attack: it is stunned for a moment (TU: event 9 sets a flag of its goal, new state 0x19, 8272BD60). PC has
// no such state; interface slot 0x12c plays a given action in a state of its own. The AI asks for the next attack in the frame in
// which the lost one ends, so the stun takes the place of that attack: slot 0x4c (attack; called at 81EA66), replaced in the
// vtable.
typedef void(__thiscall* AttackFn)(uint8_t* iface, uint32_t arg);
AttackFn g_attack;
bool Stun(uint8_t* m) {
  const Enemy* e = g_after.enemy;
  if (!e || g_after.result != 2 || !(Call(Foe(m), 0x128) & 0xff)) return false;
  g_after.enemy = nullptr;
  Log("clash: the Prince won, the enemy is stunned");
  Call(Foe(m), 0x12c, e->stunned, 0, 0);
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
  if (Stun(m)) return;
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
  int level = *(int*)(m + 0x880);
  const Settings& s = e->ai[level < 1 ? 0 : level > 4 ? 3 : level - 1];
  if (ai.who != Entity(Foe(m)) || ai.arena != *(void**)(m + 0x764) || now + s.delay < ai.next) {
    bool atOnce = DuelEventFlag(2);  // EnemySpawnEvent f2: the fight starts with a charge (event 0x48 with 0)
    if (atOnce) {
      *(uint64_t*)timer = *(uint64_t*)(timer + 8) = *(uint64_t*)Sym("g_GameClock");
      *(uint64_t*)(timer + 0x10) = 0;
    }
    ai = {Entity(Foe(m)), *(void**)(m + 0x764), *(uint64_t*)timer, 0, atOnce};
    Log("clash: %s, level %d, first charge %s", e->name, level, atOnce ? "at once" : "later");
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
uint8_t __fastcall TryAttackHook(uint8_t* goal, void*) {
  uint8_t* m = DuelMgr();
  bool ours = m && !TestMode() && EpilogueActive() && *(int*)(m + 0x34) == 0 && Usable(Prince(m)) && Usable(Foe(m)) &&
              *(uint8_t**)(goal + 0x14) == Entity(Foe(m));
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
  if (!m) { EndEffects(nullptr, false); g_prompt = false; }  // the prompt's listeners are gone with the manager
  if (!g_create || !g_stance || !g_findDefence || !g_tryAttack || !m) return;
  if (g.obj && *(uint8_t**)(m + 0x774) != g.obj && *(uint8_t**)(m + 0x778) != g.obj) {
    Log("clash: dropped by the duel manager");
    EndEffects(m, false);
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
    static int last[4];
    int st[4] = {State(Prince(m)), State(Foe(m)), Guarding(Prince(m)), Guarding(Foe(m))};
    if (memcmp(st, last, sizeof st)) Log("test: states Prince %d, enemy %d, guards %d %d, distance %.1f, interaction %d", st[0], st[1], st[2], st[3], Dist(m), *(int*)(m + 0x77c));
    memcpy(last, st, sizeof st);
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
  Log("clash hooks: %s", g_create && g_stance && g_findDefence && g_tryAttack ? "ok" : "FAIL");
}
