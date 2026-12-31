// Cheats (unsealed.ini [Trainer], all off by default). Our own addition, in the main game and in the Epilogue.
//
// NoDamage: see PrinceHitHook.
// ElikaNeverDown: see ElikaEventHook.
//
// OneHitKill: whatever hurts the enemy of a fight goes through 0x7F8CC0 (enemy's goal, damage, flags): blows, breakable objects, damage over time.
// Flag 2 = a hit, 1 = the weak state multiplies it (goal +0x75c). It takes the damage from his health, and at 0 the health object lets him die (its
// slot 9). Here a hit gets as much damage as he has health left, the rest is up to the game. Blows that he is immune to never get here.
// Scripts can protect him (behaviour +0x90, slot 0x148): then he loses no health at all, and hits stay as they are.
//
// Two enemies of the Epilogue are immune to blows, there a blow that lands brings on what beats them. It is seen where the enemy's hit reaction
// starts (0x802EB0), which also decides whether the blow throws him at something behind him: actor +0x140, filled by 0x8222B0.
// - The Warrior of the shape-shift fights becomes the Hunter, as after a lost ledge struggle.
// - The King in the ballroom (three arenas): both fighters are put next to the ledge, in the last arena next to the throne, right before the game
//   looks behind him. So the blow throws him at it and the game's own struggle starts.
#include "extras/trainer.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "dlc/dlcworld.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include "fight/shapeshift.h"
#include <cstdint>

using namespace fighters;

namespace {

constexpr int kWeakFactor = 1, kHit = 2;
bool Protected(uint8_t* entity) {
  void* b = ((void*(__thiscall*)(void*))Sym("Entity_GetBehavior"))(entity);
  return b && ((uint8_t(__thiscall*)(void*))(*(void***)b)[0x148 / 4])(b);
}

// Where the King of the ballroom can be thrown at something: he stands at x, y with his back to it, the Prince in front of him.
struct Place {
  uint32_t arena;  // DuelArena component
  float x, y;
};
const Place kPlaces[] = {{0xc31249c1, 1038, 42.3f}, {0xc31249e1, 1063, 42.2f}, {0xc31249d3, 1106.5f, 42.2f}};
constexpr float kApart = 1.8f;  // the Prince's distance, all three things are in the direction of +x
const Place* PlaceOf(uint8_t* m) {
  if (!EpilogueActive() || *(int*)(m + 0x34) != 0) return nullptr;
  uint32_t arena = DuelObjId(Entity(m + 0x764));  // the same handle layout
  for (const Place& p : kPlaces)
    if (p.arena == arena) return &p;
  return nullptr;
}
void Put(uint8_t* entity, float x, float y, float z, float facing) {
  alignas(16) float place[4][4] = {{0, -facing, 0, 0}, {facing, 0, 0, 0}, {0, 0, 1, 0}, {x, y, z, 1}};  // right, forward, up, position
  MoveEntity(entity, place[3]);
  ((void(__thiscall*)(void*, const void*))Sym("Entity_SetTransform"))(entity, place);
}

typedef void(__thiscall* FighterFn)(uint8_t* self);  // self +0x6c: the entity
FighterFn g_hitEnter;
void __fastcall HitEnterHook(uint8_t* self, void*) {
  uint8_t* m = DuelMgr();
  auto* entity = *(uint8_t**)(self + 0x6c);
  if (!m || !entity || !Usable(Prince(m)) || !Usable(Foe(m)) || entity != Entity(Foe(m)) || Busy(m) || Protected(entity))
    return g_hitEnter(self);
  if (const Place* p = PlaceOf(m)) {
    float z = *(float*)(Entity(Prince(m)) + 0x48) + 0.1f;
    Put(entity, p->x, p->y, z, -1);
    Put(Entity(Prince(m)), p->x - kApart, p->y, z, 1);
    ((FighterFn)Sym("DuelFighter_LookBehind"))(self);
    g_hitEnter(self);
    Log("trainer: the King is put at %.1f %.1f %.1f, behind him type %d at %.1f m, thrown %d", p->x, p->y, z, *(int*)(Foe(m) + 0x170),
        sqrtf(*(float*)(Foe(m) + 0x140)), self[0x458]);
    return;
  }
  g_hitEnter(self);
  if (ShapeShiftAfterLedge() && !Busy(m)) {
    Log("trainer: the Warrior is hit and changes");
    ShapeShiftRequest(false);
  }
}

typedef void(__thiscall* ApplyDamageFn)(uint8_t* goal, int damage, int flags);
ApplyDamageFn g_applyDamage;
void __fastcall ApplyDamageHook(uint8_t* goal, void*, int damage, int flags) {
  uint8_t* m = DuelMgr();
  auto* entity = *(uint8_t**)(goal + 0x14);
  void* health = m && entity && entity == Entity(Foe(m)) ? *(void**)(Foe(m) + 0x254) : nullptr;
  if (health && damage > 0 && (flags & kHit) && !Protected(entity) && !PlaceOf(m)) {
    int left = ((int(__thiscall*)(void*))(*(void***)health)[2])(health);
    if (damage < left) {
      Log("trainer: hit of %d raised to %d, all the enemy has left", damage, left);
      damage = left;
      flags &= ~kWeakFactor;  // a factor below 1 would leave him alive
    }
  }
  g_applyDamage(goal, damage, flags);
}

// The Prince's health object (0xD6CC60): he has no points, a hit makes him wounded, and one while he is wounded lets Elika save him.
typedef void(__thiscall* HealthFn)(void* health, int v);
HealthFn g_princeHit, g_setWounded;
void __fastcall PrinceHitHook(void*, void*, int) { Log("trainer: the Prince is not wounded"); }
void __fastcall SetWoundedHook(void* health, void*, int on) {
  if (!(on & 0xff)) return g_setWounded(health, on);
  Log("trainer: the Prince is not wounded");
}

void InstallNoDamage() {
  static const uint8_t kHitProlog[] = {0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x47, 0x04};  // push esi; push edi; mov edi, ecx; mov eax, [edi+4]
  static const uint8_t kSetProlog[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x04};        // push esi; mov esi, ecx; mov eax, [esi+4]
  uintptr_t hit = Sym("PrinceHealth_Hit"), set = Sym("PrinceHealth_SetWounded");
  if (hit) g_princeHit = (HealthFn)Detour(hit, (void*)&PrinceHitHook, sizeof kHitProlog, kHitProlog);
  if (set) g_setWounded = (HealthFn)Detour(set, (void*)&SetWoundedHook, sizeof kSetProlog, kSetProlog);
  Log("trainer: no damage %s", g_princeHit && g_setWounded ? "on" : "FAILED");
}

// Duel events of Elika's behaviour. 0x1e: the enemy who caught her lets go of her, with int 1 he throws her down: then +0x124 = 1 asks for the
// knocked-down state, in which she cannot help until she gets up. Event 0x30 asks for the same: a fight whose scene leaves her on the ground.
typedef void(__thiscall* ElikaEventFn)(uint8_t* self, uint8_t* ev);
ElikaEventFn g_elikaEvent;
void __fastcall ElikaEventHook(uint8_t* self, void*, uint8_t* ev) {
  auto& down = *(int*)(self + 0x124);
  int before = down;
  g_elikaEvent(self, ev);
  if (*(int*)(ev + 0x14) != 0x1e || down != 1 || before) return;
  down = 0;
  Log("trainer: Elika stays on her feet");
}
void InstallElikaUp() {
  static const uint8_t kProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  if (uintptr_t f = Sym("ElikaDuel_OnEvent")) g_elikaEvent = (ElikaEventFn)Detour(f, (void*)&ElikaEventHook, sizeof kProlog, kProlog);
  Log("trainer: Elika never goes down %s", g_elikaEvent ? "on" : "FAILED");
}

}  // namespace

bool TrainerOneHitKill() { return g_applyDamage != nullptr; }

void InstallTrainer() {
  if (ConfigOn("Trainer", "NoDamage")) InstallNoDamage();
  if (ConfigOn("Trainer", "ElikaNeverDown")) InstallElikaUp();
  if (!ConfigOn("Trainer", "OneHitKill")) return;
  static const uint8_t kProlog[] = {0x53, 0x8B, 0x5C, 0x24, 0x08};  // push ebx; mov ebx, [esp+8]
  if (uintptr_t f = Sym("DuelGoal_ApplyDamage")) g_applyDamage = (ApplyDamageFn)Detour(f, (void*)&ApplyDamageHook, sizeof kProlog, kProlog);
  static const uint8_t kHitProlog[] = {0x83, 0xEC, 0x60, 0x53,
                                       0x55, 0x56, 0x8B, 0xF1};  // sub esp, 0x60; push ebx; push ebp; push esi; mov esi, ecx
  uintptr_t hit = Sym("DuelFighter_HitEnter");
  if (hit && Sym("DuelFighter_LookBehind")) g_hitEnter = (FighterFn)Detour(hit, (void*)&HitEnterHook, sizeof kHitProlog, kHitProlog);
  Log("trainer: one hit kill %s, immune enemies %s", g_applyDamage ? "on" : "FAILED", g_hitEnter ? "on" : "FAILED");
}
