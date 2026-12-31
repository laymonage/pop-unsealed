// Cheats for the player's side of a fight (unsealed.ini [Trainer]): NoDamage, see PrinceHitHook, and ElikaNeverDown, see ElikaEventHook.
#include "trainer/trainer.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstdint>

namespace {

// The Prince's health object (0xD6CC60): he has no points, a hit makes him wounded, and one while he is wounded lets Elika save him.
typedef void(__thiscall* HealthFn)(void* health, int v);
HealthFn g_princeHit, g_setWounded;
void __fastcall PrinceHitHook(void*, void*, int) { Log("trainer: the Prince is not wounded"); }
void __fastcall SetWoundedHook(void* health, void*, int on) {
  if (!(on & 0xff)) return g_setWounded(health, on);
  Log("trainer: the Prince is not wounded");
}

}  // namespace

void InstallNoDamage() {
  static const uint8_t kHitProlog[] = {0x56, 0x57, 0x8B, 0xF9, 0x8B, 0x47, 0x04};  // push esi; push edi; mov edi, ecx; mov eax, [edi+4]
  static const uint8_t kSetProlog[] = {0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x04};        // push esi; mov esi, ecx; mov eax, [esi+4]
  uintptr_t hit = Sym("PrinceHealth_Hit"), set = Sym("PrinceHealth_SetWounded");
  if (hit) g_princeHit = (HealthFn)Detour(hit, (void*)&PrinceHitHook, sizeof kHitProlog, kHitProlog);
  if (set) g_setWounded = (HealthFn)Detour(set, (void*)&SetWoundedHook, sizeof kSetProlog, kSetProlog);
  Log("trainer: no damage %s", g_princeHit && g_setWounded ? "on" : "FAILED");
}

namespace {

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
}  // namespace

void InstallElikaUp() {
  static const uint8_t kProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  if (uintptr_t f = Sym("ElikaDuel_OnEvent")) g_elikaEvent = (ElikaEventFn)Detour(f, (void*)&ElikaEventHook, sizeof kProlog, kProlog);
  Log("trainer: Elika never goes down %s", g_elikaEvent ? "on" : "FAILED");
}
