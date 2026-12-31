// Cheats (unsealed.ini [Trainer], all off by default). Our own addition, in the main game and in the Epilogue.
//
// OneHitKill: whatever hurts the enemy of a fight goes through 0x7F8CC0 (enemy's goal, damage, flags): blows, breakable objects, damage over time.
// Flag 2 = a hit, 1 = the weak state multiplies it (goal +0x75c). It takes the damage from his health, and at 0 the health object lets him die (its
// slot 9). Here a hit gets as much damage as he has health left, the rest is up to the game. Blows that he is immune to never get here.
// Scripts can protect him (behaviour +0x90, slot 0x148): then he loses no health at all, and hits stay as they are.
#include "extras/trainer.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "fight/fighters.h"
#include <cstdint>

using namespace fighters;

namespace {

constexpr int kWeakFactor = 1, kHit = 2;
bool Protected(uint8_t* entity) {
  void* b = ((void*(__thiscall*)(void*))Sym("Entity_GetBehavior"))(entity);
  return b && ((uint8_t(__thiscall*)(void*))(*(void***)b)[0x148 / 4])(b);
}

typedef void(__thiscall* ApplyDamageFn)(uint8_t* goal, int damage, int flags);
ApplyDamageFn g_applyDamage;
void __fastcall ApplyDamageHook(uint8_t* goal, void*, int damage, int flags) {
  uint8_t* m = DuelMgr();
  auto* entity = *(uint8_t**)(goal + 0x14);
  void* health = m && entity && entity == Entity(Foe(m)) ? *(void**)(Foe(m) + 0x254) : nullptr;
  if (health && damage > 0 && (flags & kHit) && !Protected(entity)) {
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

void InstallTrainer() {
  if (!ConfigOn("Trainer", "OneHitKill")) return;
  static const uint8_t kProlog[] = {0x53, 0x8B, 0x5C, 0x24, 0x08};  // push ebx; mov ebx, [esp+8]
  if (uintptr_t f = Sym("DuelGoal_ApplyDamage")) g_applyDamage = (ApplyDamageFn)Detour(f, (void*)&ApplyDamageHook, sizeof kProlog, kProlog);
  Log("trainer: one hit kill %s", g_applyDamage ? "on" : "FAILED");
}
