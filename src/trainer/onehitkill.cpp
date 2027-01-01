// Cheat OneHitKill (unsealed.ini [Trainer]).
//
// Whatever hurts the enemy of a fight goes through 0x7F8CC0 (enemy's goal, damage, flags): blows, breakable objects, damage over time.
// Flag 2 = a hit, 1 = the weak state multiplies it (goal +0x75c). It takes the damage from his health, and at 0 the health object lets him die (its
// slot 9). Here a hit gets as much damage as he has health left, the rest is up to the game. Blows that he is immune to never get here.
// Scripts can protect him (behaviour +0x90, slot 0x148): then he loses no health at all, and hits stay as they are.
//
// Two enemies of the Epilogue are immune to blows, there a blow that lands brings on what beats them. It is seen where the enemy's hit reaction
// starts (0x802EB0), which also decides whether the blow throws him at something behind him: actor +0x140, filled by 0x8222B0.
// - The Warrior of the shape-shift fights becomes the Hunter, as after a lost ledge struggle.
// - The King in the ballroom (three arenas): both fighters are put next to the ledge, in the last arena next to the throne, right before the game
//   looks behind him. So the blow throws him at it and the game's own struggle starts.
#include "trainer/trainer.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "dlc/dlcworld.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include "fight/shapeshift.h"
#include <cstdint>
#include <cstring>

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

}  // namespace

bool TrainerBeatImmune(uint8_t* m) {
  constexpr int kStruggle = 2;  // interaction type
  if (!g_hitEnter || Protected(Entity(Foe(m)))) return false;
  if (const Place* p = PlaceOf(m)) {
    float z = *(float*)(Entity(Prince(m)) + 0x48) + 0.1f;
    Put(Entity(Foe(m)), p->x, p->y, z, -1);
    Put(Entity(Prince(m)), p->x - kApart, p->y, z, 1);
    ((FighterFn)Sym("DuelFighter_LookBehind"))(*(uint8_t**)(Foe(m) + 0x244) - 0x68);  // the fighter that the interface belongs to
    // The struggle asks the interface what is behind him. Only the state in which he is thrown copies it there: distance, point, normal, type.
    memcpy((void*)(uintptr_t)Call(Foe(m), 0x1ec), Foe(m) + 0x140, 0x34);
    bool ok = ((uint32_t(__thiscall*)(uint8_t*, int))Sym("DuelMgr_StartInteraction"))(m, kStruggle) & 0xff;
    Log("test: struggle with the King, type %d behind him: %s", *(int*)(Foe(m) + 0x170), ok ? "started" : "refused");
    return true;
  }
  if (!ShapeShiftAfterLedge()) return false;
  Log("test: the Warrior changes");
  ShapeShiftRequest(false);
  return true;
}

bool TrainerOneHitKill() { return g_applyDamage != nullptr; }

void InstallOneHitKill() {
  static const uint8_t kProlog[] = {0x53, 0x8B, 0x5C, 0x24, 0x08};  // push ebx; mov ebx, [esp+8]
  if (uintptr_t f = Sym("DuelGoal_ApplyDamage")) g_applyDamage = (ApplyDamageFn)Detour(f, (void*)&ApplyDamageHook, sizeof kProlog, kProlog);
  static const uint8_t kHitProlog[] = {0x83, 0xEC, 0x60, 0x53,
                                       0x55, 0x56, 0x8B, 0xF1};  // sub esp, 0x60; push ebx; push ebp; push esi; mov esi, ecx
  uintptr_t hit = Sym("DuelFighter_HitEnter");
  if (hit && Sym("DuelFighter_LookBehind")) g_hitEnter = (FighterFn)Detour(hit, (void*)&HitEnterHook, sizeof kHitProlog, kHitProlog);
  Log("trainer: one hit kill %s, immune enemies %s", g_applyDamage ? "on" : "FAILED", g_hitEnter ? "on" : "FAILED");
}
