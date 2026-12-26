// What the title update changed in the enemy's goal while the Epilogue is active (event handler 82742D28, PC 0x8290A0):
// - OpponentHurtBeg (0xd) only hides a prompt; the enemy keeps his attack chain, he does not back off.
// - The chance to deflect: when the Prince is hurt although he guards and the enemy goes on with his attack, the enemy gets OpponentMustDeflect
//   (0x41), which shows the button prompt, and slow motion starts (8272D458, the start of CGST_Hurt; PC 0x813550).
// - Elika comes on foot more often (82732C90).
// - The enemy's state is not reset by its timer while an interaction runs (826FE710, PC 0x7EFA90).
// - The enemy may attack a Prince who is hurt (826CDEE0, PC 0x7C89E0).
// - The King's weak state goes by the difficulty (826FF930, PC 0x7F0B90).
// - A lost clash (damage type 0x11) does not hurt the Prince (8277D290, PC 0x74C350) nor the enemy (82713308, PC 0x7FF340), and an enemy that is
//   immune by the arena's flag f5 loses nothing by a breakable object (type 0x10) either.
// - The attack that follows a charge does not start the timer of the enemy's phase (8272CB10, 82743344).
#include "fight/duelevents.h"
#include "fight/clash.h"
#include "dlc/dlcworld.h"
#include "fight/duel.h"
#include "core/engine.h"
#include "fight/fighters.h"
#include "core/log.h"
#include "core/patch.h"
#include "fight/shapeshift.h"
#include <windows.h>
#include <cmath>
#include <cstring>

using namespace fighters;

namespace {

constexpr int kComplexBeg = 0x3b, kDamage = 1, kBreakable = 0x10, kClashDamage = 0x11;  // damage type: event +0x18
constexpr int kHurtBeg = 0xd, kMustDeflect = 0x41, kBlockHit = 0x40;
bool g_testGuard;  // UNSEALED_TEST_DEFLECT=1: as if the Prince guarded whenever he is hurt

bool PrinceGuards(uint8_t* m) { return g_testGuard || Guarding(Prince(m)); }
// The attack that a selector (actor +0x250, goal +0x5f8) is busy with; +0x30 = its type.
uint8_t* CurrentAttack(void* selector) {
  return selector ? ((uint8_t*(__thiscall*)(void*))(*(void***)selector)[0x14 / 4])(selector) : nullptr;
}

// Goal: +0x774 = its prompt is shown. The native code hides it only during an attack chain (+0x3c) of kind 8 or 9; the TU has a second flag
// (+0x775), set for the prompt of event 0x41, which is hidden in a chain of any kind.
const uint8_t* g_anyKind;  // the goal that has the second flag
void HidePrompt(uint8_t* m, uint8_t* goal, bool success) {
  auto* chain = *(uint8_t**)(goal + 0x3c);
  int kind = chain ? *(int*)(chain + 8) : 0;
  if (!goal[0x774] || !chain || (kind != 8 && kind != 9 && g_anyKind != goal)) return;
  ((void(__thiscall*)(void*, int))Sym("Prompt_Hide"))(m + 0x20, success);
  goal[0x774] = 0;
  if (g_anyKind == goal) Log("deflect: prompt hidden (%s)", success ? "success" : "failed");
  g_anyKind = nullptr;
}
bool MustDeflect(uint8_t* m, uint8_t* goal) {  // TU 827434F8
  uint8_t* attack = CurrentAttack(*(void**)(goal + 0x5f8));
  int type = attack ? *(int*)(attack + 0x30) : 0;
  bool guard = Usable(Prince(m)) && PrinceGuards(m) && type != 4 && type != 5;
  void* native = *(void**)(goal + 0x3b4);
  if (!guard && !(((uint32_t(__thiscall*)(void*))(*(void***)native)[0xd4 / 4])(native) & 0xff)) {
    Log("deflect: no prompt (attack type %d)", type);
    return false;
  }
  if (goal[0x774]) ((void(__thiscall*)(void*, int))Sym("Prompt_Hide"))(m + 0x20, 0);
  ((void(__thiscall*)(void*, int, int))Sym("Prompt_Show"))(m + 0xc, 0, 0xc);  // 0 = press once
  goal[0x774] = 1;
  g_anyKind = goal;
  Log("deflect: prompt shown (attack type %d)", type);
  return true;
}

typedef void(__thiscall* EventFn)(uint8_t* goal, uint8_t* ev);
EventFn g_onEvent;
void __fastcall EventHook(uint8_t* goal, void*, uint8_t* ev) {
  int type = *(int*)(ev + 0x14);
  uint8_t* m = DuelMgr();
  if (!goal[0x774] && g_anyKind == goal) {
    g_anyKind = nullptr;
    Log("deflect: prompt hidden by the game");
  }
  if (m && EpilogueActive() && *(uint8_t**)(goal + 0x7d8) != goal + 0x7f8) {  // the goal is in use
    switch (type) {
      case kHurtBeg: HidePrompt(m, goal, false); return;
      case kMustDeflect: MustDeflect(m, goal); return;
      case kBlockHit: HidePrompt(m, goal, true); break;
      case 0x27: HidePrompt(m, goal, false); break;
      case 0x10:
      case 0x11:
        if (*(int*)(goal + 0x3b0) <= 1) HidePrompt(m, goal, false);
        break;
    }
  }
  g_onEvent(goal, ev);
  // +0x639: the end of this complex attack starts the timer +0x640.
  if (type == kComplexBeg && m && EpilogueActive() && ClashAttackRuns() && *(uint8_t**)(goal + 0x14) == Entity(Foe(m)) && goal[0x639]) {
    goal[0x639] = 0;
    Log("duel: the attack after the charge does not start the phase timer");
  }
  ShapeShiftOnEvent(goal, type);
}

// Damage for the Prince (self +0x904: the duel manager, +0x990: he can be hurt, +0x900: type of the last damage) and for the enemy.
typedef void(__thiscall* DamageFn)(uint8_t* self, uint8_t* ev);
DamageFn g_princeDamage, g_enemyDamage;
void __fastcall PrinceDamageHook(uint8_t* self, void*, uint8_t* ev) {
  if (*(int*)(ev + 0x14) != kDamage || *(int*)(ev + 0x18) != kClashDamage || !EpilogueActive()) return g_princeDamage(self, ev);
  if (*(void**)(self + 0x904) && self[0x990]) *(int*)(self + 0x900) = kClashDamage;
  Log("clash: the lost clash does not hurt the Prince");
}
void __fastcall EnemyDamageHook(uint8_t* goal, void*, uint8_t* ev) {
  int type = *(int*)(ev + 0x18);
  uint8_t* m = DuelMgr();
  if (*(int*)(ev + 0x14) == kDamage && m && EpilogueActive()) {
    if (type == kClashDamage) {
      Log("clash: the lost clash does not hurt the enemy");
      return;
    }
    if (type == kBreakable && DuelEventFlag(5)) {
      if (*(uint8_t**)(goal + 0x14) == Entity(Foe(m)) && *(uint8_t**)(Foe(m) + 0x248) && (*(uint8_t**)(Foe(m) + 0x248))[0x5f0])
        ((void(__thiscall*)(uint8_t*, int))Sym("DuelGoal_EnterWeakState"))(goal, 3);  // as the native code does before the damage
      Log("duel: the enemy is immune to the breakable object");
      return;
    }
  }
  g_enemyDamage(goal, ev);
}

// A fighter's hurt state begins. self = the fighter, his interface is inside, at +0x68.
typedef void(__thiscall* HurtFn)(uint8_t* self);
HurtFn g_hurt;
void __fastcall HurtHook(uint8_t* self, void*) {
  g_hurt(self);  // sends OpponentHurtBeg
  uint8_t* m = DuelMgr();
  if (g_testGuard && m && Usable(Prince(m)) && Usable(Foe(m)))
    Log("test: hurt: %s, fight state %d, thrown %u, guard %u, enemy attack %p",
        *(uint8_t**)(Prince(m) + 0x244) == self + 0x68 ? "Prince" : "other", *(int*)(m + 0x34), self[0x458], Guarding(Prince(m)),
        CurrentAttack(*(void**)(Foe(m) + 0x250)));
  if (!m || !EpilogueActive() || *(int*)(m + 0x34) == 1 || !Usable(Prince(m)) || !Usable(Foe(m))) return;
  if (*(uint8_t**)(Prince(m) + 0x244) != self + 0x68 || self[0x458] || !PrinceGuards(m))
    return;  // +0x458: the hit throws him at a wall or a ledge
  if (!CurrentAttack(*(void**)(Foe(m) + 0x250))) return;
  Log("deflect: the Prince is hurt while he guards");
  ((void(__thiscall*)(uint8_t*, int, void*, float, int))Sym("DuelMgr_SendEvent"))(m, kMustDeflect, Entity(Foe(m)), 0, 0);
  auto* t = *(uint8_t**)Sym("g_TimeMgrPtr");
  if (t && !(*(uint32_t*)(t + 0x14) & 0x3fff))  // none running. Speed: DLCGameplaySettingsAddon +0x34; fade in, hold, fade out
    ((void(__thiscall*)(void*, float, float, float, float))Sym("SlowMotion_Start"))(t, 0.4f, 0, 1.0f, 0.5f);
}

// Update of the enemy's goal. Its timer (+0x660 start, +0x668 end) puts the enemy back into his normal state; +0x670 = the time it was stopped at,
// used instead of the clock when it is not 0. During an interaction it must wait: stopped at 1 it does not run out.
typedef void(__thiscall* StepFn)(uint8_t* goal);
StepFn g_step;
void __fastcall StepHook(uint8_t* goal, void*) {
  uint8_t* m = DuelMgr();
  auto& stopped = *(uint64_t*)(goal + 0x670);
  bool hold = m && EpilogueActive() && Busy(m) && !stopped && *(uint64_t*)(goal + 0x668) > 1;
  if (hold) stopped = 1;
  g_step(goal);
  if (hold && stopped == 1) stopped = 0;
}

// May the Prince be attacked? The TU leaves out the test "he is hurt" (slot 0xec).
typedef uint32_t(__thiscall* AttackableFn)(uint8_t* m);
AttackableFn g_attackable;
uint32_t __fastcall AttackableHook(uint8_t* m, void*) {
  if (!EpilogueActive() || *(int*)(m + 0x34) != 0 || !*(void**)(Prince(m) + 0x244)) return g_attackable(m);
  static const int kBusy[] = {0xbc, 0xd0, 0xe4, 0xd8};
  for (int slot : kBusy)
    if (Call(Prince(m), slot) & 0xff) return 0;
  if (Call(Prince(m), 0xec) & 0xff) {
    static double last;
    if (Now() - last > 5 || Now() < last) Log("duel: the Prince is hurt, the enemy may attack all the same");
    last = Now();
  }
  return 1;
}

// May the enemy change to the attack mode that is asked for (+0x630)? A forced change (+0x63b) may always; in the TU (826FE108) not during the stun
// after a clash that he lost (state 0x19), then the normal rules decide.
typedef uint8_t(__thiscall* MayChangeFn)(uint8_t* goal, int mode);
MayChangeFn g_mayChange;
uint8_t __fastcall MayChangeHook(uint8_t* goal, void*, int mode) {
  if (*(int*)(goal + 0x630) != mode || !goal[0x63b] || !EpilogueActive() || !ClashStunned(*(uint8_t**)(goal + 0x14)))
    return g_mayChange(goal, mode);
  uint8_t forced = goal[0x63b];
  goal[0x63b] = 0;
  uint8_t r = g_mayChange(goal, mode);
  goal[0x63b] = forced;
  static double last;
  if (Now() - last > 5 || Now() < last) Log("duel: attack mode %d is forced on a stunned enemy: %s", mode, r ? "allowed" : "waits");
  last = Now();
  return r;
}

// The King's weak state. PC takes it from the list in the goal's data (+0x64, count +0x68), which has one entry: damage x100. The TU takes the list
// of the difficulty from his DLCBehaviorAddon (b6d04083, GoDuelDataAddon +4 + 0x34 * level + 0x28); no other enemy of the Epilogue has an entry.
struct WeakState {
  void* vtable;
  int type;
  float seconds, damage, struggle;
  uint8_t flags[4];
};
bool IsKing(const uint8_t* e) {
  int t = *(const int*)(e + 0xc4 + 8);
  return t == 0xd || t == 0x12;
}  // as in clash.cpp
WeakState g_kingWeak[] = {{0, 1, 3, 100, 1}, {0, 1, 3, 175, .4f}, {0, 1, 3, 90, .75f}, {0, 1, 3, 45, 1}, {0, 0, 0, 0, 1}};
typedef void(__thiscall* WeakFn)(uint8_t* goal, int type);
WeakFn g_weak;
void __fastcall WeakHook(uint8_t* goal, void*, int type) {
  uint8_t* m = DuelMgr();
  auto* e = *(uint8_t**)(goal + 0x14);
  int level = m ? *(int*)(m + 0x880) : -1;
  if (!EpilogueActive() || !e || !IsKing(e) || level < 0 || level > 4) return g_weak(goal, type);
  auto* data = *(uint8_t**)(goal + 0x18);
  auto*& list = *(WeakState***)(data + 0x64);
  auto& count = *(uint32_t*)(data + 0x68);
  auto* oldList = list;
  uint32_t oldCount = count;
  WeakState* one = &g_kingWeak[level];
  list = &one;
  count = (oldCount & ~0x3fffu) | 1;
  g_weak(goal, type);
  list = oldList;
  count = oldCount;
  Log("duel: the King is weak (type %d, level %d): damage x%g, struggle x%g", type, level, *(float*)(goal + 0x75c),
      *(float*)(goal + 0x760));
}

// Elika is needed next to the Prince (0x8173A0, TU 82732C90). PC teleports her when she is more than 5 m away at another height, more than 8 m away,
// or something is between them. The TU leaves her alone when the 8 m are the only reason, so she comes on foot.
uint8_t g_blocked;
void *g_blockedNext, *g_teleport, *g_noTeleport;
uint8_t __cdecl ComesOnFoot(const uint8_t* frame) {
  float dist = *(const float*)(frame + 0x70), height = std::fabs(*(const float*)(frame + 0x58));
  if (!EpilogueActive() || g_blocked || (dist > 5 && height > 0.2f)) return 0;
  static double last;
  if (Now() - last > 5 || Now() < last) Log("duel: Elika is %.1f m away and comes on foot", dist);
  last = Now();
  return 1;
}
__declspec(naked) void BlockedStub() {  // al = something is between them
  __asm {
    mov g_blocked, al
    jmp g_blockedNext
  }
}
__declspec(naked) void TeleportStub() {
  __asm {
    pushad
    lea eax, [esp + 32]
    push eax
    call ComesOnFoot
    add esp, 4
    test al, al
    popad
    jnz stay
    jmp g_teleport
  stay:
    jmp g_noTeleport
  }
}
bool InstallElikaHook() {
  auto* f = (uint8_t*)Sym("DuelMgr_FetchElika");
  static const uint8_t kBlocked[] = {0xF3, 0x0F, 0x10, 0x44, 0x24, 0x70};  // movss xmm0, [esp+0x70]
  static const uint8_t kTeleport[] = {0x89, 0x16, 0x8B, 0x15}, kEnd[] = {0x8D, 0x8C, 0x24, 0xE0, 0x00, 0x00, 0x00};
  if (memcmp(f + 0x1ca, kBlocked, sizeof kBlocked) || memcmp(f + 0x311, kTeleport, sizeof kTeleport) ||
      memcmp(f + 0x366, kEnd, sizeof kEnd))
    return false;
  g_noTeleport = f + 0x366;
  g_blockedNext = Detour((uintptr_t)f + 0x1ca, (void*)&BlockedStub, sizeof kBlocked, kBlocked);
  g_teleport = Detour((uintptr_t)f + 0x311, (void*)&TeleportStub, 8, nullptr);  // mov [esi], edx; mov edx, [clock + 4]
  return true;
}

}  // namespace

bool InstallDuelEventHooks() {
  g_testGuard = GetEnvironmentVariableA("UNSEALED_TEST_DEFLECT", nullptr, 0) != 0;
  static const uint8_t kEvent[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  g_onEvent = (EventFn)Detour(Sym("DuelGoal_OnEvent"), (void*)&EventHook, sizeof kEvent, kEvent);
  static const uint8_t kHurt[] = {0x83, 0xEC, 0x0C, 0x53, 0x56, 0x8B, 0xF1};  // sub esp, 0xc; push ebx; push esi; mov esi, ecx
  g_hurt = (HurtFn)Detour(Sym("DuelFighter_HurtEnter"), (void*)&HurtHook, sizeof kHurt, kHurt);
  static const uint8_t kStep[] = {0x51, 0x56, 0x8B, 0xF1, 0x83, 0xBE,
                                  0x2C, 0x06, 0x00, 0x00, 0x07};  // push ecx; push esi; mov esi, ecx; cmp [esi+0x62c], 7
  g_step = (StepFn)Detour(Sym("DuelGoal_Update"), (void*)&StepHook, sizeof kStep, kStep);
  static const uint8_t kAttackable[] = {0x56, 0x8B, 0xF1, 0x83, 0x7E, 0x34, 0x00};  // push esi; mov esi, ecx; cmp [esi+0x34], 0
  g_attackable = (AttackableFn)Detour(Sym("DuelMgr_PrinceAttackable"), (void*)&AttackableHook, sizeof kAttackable, kAttackable);
  static const uint8_t kWeak[] = {0x56, 0x8B, 0x71, 0x18, 0x33, 0xD2};  // push esi; mov esi, [ecx+0x18]; xor edx, edx
  g_weak = (WeakFn)Detour(Sym("DuelGoal_EnterWeakState"), (void*)&WeakHook, sizeof kWeak, kWeak);
  static const uint8_t kPrinceDamage[] = {0x56, 0x8B, 0xF1, 0x8B, 0x8E,
                                          0x04, 0x09, 0x00, 0x00};  // push esi; mov esi, ecx; mov ecx, [esi+0x904]
  g_princeDamage = (DamageFn)Detour(Sym("DuelFighter_OnDamage"), (void*)&PrinceDamageHook, sizeof kPrinceDamage, kPrinceDamage);
  static const uint8_t kEnemyDamage[] = {0x53, 0x56, 0x57, 0x8B, 0x7C, 0x24, 0x10};  // push ebx; push esi; push edi; mov edi, [esp+0x10]
  g_enemyDamage = (DamageFn)Detour(Sym("DuelGoal_OnDamage"), (void*)&EnemyDamageHook, sizeof kEnemyDamage, kEnemyDamage);
  static const uint8_t kMayChange[] = {0x53, 0x55, 0x56, 0x8B, 0xF1};  // push ebx; push ebp; push esi; mov esi, ecx
  g_mayChange = (MayChangeFn)Detour(Sym("DuelGoal_MayChangeMode"), (void*)&MayChangeHook, sizeof kMayChange, kMayChange);
  Log("duel mode hook: %s", g_mayChange ? "ok" : "FAIL");
  Log("duel damage hooks: %s %s", g_princeDamage ? "ok" : "FAIL", g_enemyDamage ? "ok" : "FAIL");
  Log("duel event hooks: %s %s %s %s %s %s", g_weak ? "ok" : "FAIL", InstallElikaHook() ? "ok" : "FAIL", g_attackable ? "ok" : "FAIL",
      g_onEvent ? "ok" : "FAIL", g_hurt ? "ok" : "FAIL", g_step ? "ok" : "FAIL");
  return g_onEvent != nullptr;
}
