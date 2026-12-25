// Motion of the looping traps (ProgressionModifier 6350f02c, type 4 = by time). An object moves along a path of length L in +0x18 seconds; +0x20 is
// the length of the acceleration (and of the braking), +0x28 the acceleration, both prepared at the start (0x8C4B00). PC and the 360 disc
// only ease in mode 1 (back and forth), adding up frames; mode 2 (loop) runs at constant speed and its clock starts again a bit late at
// every loop. The TU (823BBAD0 -> 82388550) computes the position from the time since the start in every mode, so that groups of
// traps stay in step.
#include "traps.h"
#include "dlcworld.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <cmath>
#include <cstring>

namespace {

constexpr int kByTime = 4;
enum Mode { kOnce, kBackAndForth, kLoop };

bool ByTime(const uint8_t* self) { return *(const int*)(self + 0x14) == kByTime && EpilogueActive(); }

// Distance after t seconds of a way of `length` in `total` seconds. t may be up to 2 * total: the way back (mode 1).
float Along(float t, float length, float total, float easeLength, float accel) {
  float ease = accel != 0 ? sqrtf(easeLength / accel * 2) : 0;
  if (t >= total) return length - Along(t - total, length, total, easeLength, accel);
  if (t < ease) return t * t * accel * 0.5f;
  if (t < total - ease) return (length - easeLength * 2) / (total - ease * 2) * (t - ease) + easeLength;
  return length - (total - t) * (total - t) * accel * 0.5f;
}

typedef void(__thiscall* ModFn)(uint8_t* self);
ModFn g_compute, g_wrap;
void __fastcall ComputeHook(uint8_t* self, void*) {
  float total = *(float*)(self + 0x18);
  if (!ByTime(self) || total <= 0) return g_compute(self);  // no time: position 0
  auto* path = ((uint8_t*(__thiscall*)(void*))Sym("ProgMod_Path"))(self);
  float length = path ? ((float(__thiscall*)(void*))Sym("Path_Length"))(path + 0x20) : 0;
  if (fabsf(length) <= 0.0005f) return;
  auto* clock = (const uint64_t*)(self + 0x70);  // start, end, stopped at (0 = running)
  double t = (double)(int64_t)((clock[2] ? clock[2] : *(uint64_t*)Sym("g_GameClock")) - clock[0]) / 30000.0;
  int mode = *(int*)(self + 0x2c);
  if (mode == kLoop) t = fmod(t, total);
  else if (mode == kBackAndForth) t = fmod(t, total * 2.0);
  else t = t < 0 ? 0 : t > total ? total : t;
  float pos = Along((float)t, length, total, *(float*)(self + 0x20), *(float*)(self + 0x28)) / length;
  static int told[3];
  if (mode >= 0 && mode < 3 && !told[mode]++)
    Log("traps: mode %d: %.1f m in %.2f s, eased over %.2f m (%.2f m/s2)", mode, length, total, *(float*)(self + 0x20),
        *(float*)(self + 0x28));
  *(float*)(self + 0x64) = pos;
}
// End of a loop: turning round or starting the clock again, which the TU no longer does for this type; it only limits the position to 0..1.
void __fastcall WrapHook(uint8_t* self, void*) {
  if (!ByTime(self)) return g_wrap(self);
  float& pos = *(float*)(self + 0x64);
  pos = pos > 0 ? pos < 1 ? pos : 1 : 0;
}

}  // namespace

void InstallTrapHooks() {
  static const uint8_t kCompute[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};     // push ebp; mov ebp, esp; and esp, -16
  static const uint8_t kWrap[] = {0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x14};  // push ecx; push esi; mov esi, ecx; mov eax, [esi+0x14]
  g_wrap = (ModFn)Detour(Sym("ProgMod_Wrap"), (void*)&WrapHook, sizeof kWrap, kWrap);
  if (g_wrap) g_compute = (ModFn)Detour(Sym("ProgMod_Compute"), (void*)&ComputeHook, sizeof kCompute, kCompute);
  Log("trap hooks: %s", g_compute ? "ok" : "FAIL");
}
