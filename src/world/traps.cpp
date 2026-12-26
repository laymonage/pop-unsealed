// Motion of the looping traps (ProgressionModifier 6350f02c, type 4 = by time). An object moves along a path of length L in +0x18 seconds; +0x20 is
// the length of the acceleration (and of the braking), +0x28 the acceleration, both prepared at the start (0x8C4B00). PC and the 360 disc
// only ease in mode 1 (back and forth), adding up frames; mode 2 (loop) runs at constant speed and its clock starts again a bit late at
// every loop. The TU (823BBAD0 -> 82388550) computes the position from the time since the start in every mode, so that groups of
// traps stay in step. It also restarts the clock when a blob on a wall wakes up (below).
#include "world/traps.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cmath>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>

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

// On PC the clock goes on for 1-3 s between the creation of the movers and their first frame in the game (loading, one area after the other); the
// 360 updates them all the time. A mover that has not moved yet starts at its first update after such a gap: the blob that it wakes is told
// only while it is within 0.01 of its start, and would else come a round late.
constexpr float kStarted = 1e-6f;  // instead of 0: this mover has been started
bool StartAfterGap(uint64_t* clock, float pos) {
  uint64_t now = *(uint64_t*)Sym("g_GameClock");
  if (pos != 0 || clock[2] || now < clock[0] + 9000) return false;  // 0.3 s
  clock[0] = now;
  return true;
}

// UNSEALED_TRACE_MOVERS=1: every mover each 2 s and every switch of a blob, like the hook in the recompiled 360 game (notes/recomp.md).
bool g_trace;
uint32_t PathId(const uint8_t* self) {
  auto* path = *(uint32_t* const*)(self + 0xc);  // handle, +0xc = object id
  return path ? path[3] : 0;
}
double Seconds(uint64_t clock) { return (double)clock / 30000.0; }
void TraceMover(const uint8_t* self, uint64_t now) {
  static std::unordered_map<const uint8_t*, std::pair<unsigned, uint64_t>> movers;  // updates, next line
  static std::mutex lock;
  std::lock_guard<std::mutex> l(lock);
  auto& [calls, next] = movers[self];
  calls++;
  if (now < next && now + 90000 > next) return;
  next = now + 60000;
  Log("mover %08X calls %u pos %.3f mode %d now %.2f start %.2f", PathId(self), calls, *(const float*)(self + 0x64),
      *(const int*)(self + 0x2c), Seconds(now), Seconds(*(const uint64_t*)(self + 0x70)));
}

typedef void(__thiscall* ModFn)(uint8_t* self);
ModFn g_compute, g_wrap;
void __fastcall ComputeHook(uint8_t* self, void*) {
  float total = *(float*)(self + 0x18);
  if (!ByTime(self) || total <= 0) return g_compute(self);  // no time: position 0
  auto* path = ((uint8_t*(__thiscall*)(void*))Sym("ProgMod_Path"))(self);
  float length = path ? ((float(__thiscall*)(void*))Sym("Path_Length"))(path + 0x20) : 0;
  if (fabsf(length) <= 0.0005f) return;
  auto* clock = (uint64_t*)(self + 0x70);  // start, end, stopped at (0 = running)
  int mode = *(int*)(self + 0x2c);
  bool first = mode != kOnce && StartAfterGap(clock, *(float*)(self + 0x64));
  double t = (double)(int64_t)((clock[2] ? clock[2] : *(uint64_t*)Sym("g_GameClock")) - clock[0]) / 30000.0;
  if (mode == kLoop) t = fmod(t, total);
  else if (mode == kBackAndForth) t = fmod(t, total * 2.0);
  else t = t < 0 ? 0 : t > total ? total : t;
  float pos = Along((float)t, length, total, *(float*)(self + 0x20), *(float*)(self + 0x28)) / length;
  static int told[3];
  if (mode >= 0 && mode < 3 && !told[mode]++)
    Log("traps: mode %d: %.1f m in %.2f s, eased over %.2f m (%.2f m/s2)", mode, length, total, *(float*)(self + 0x20),
        *(float*)(self + 0x28));
  *(float*)(self + 0x64) = first ? kStarted : pos;
  if (g_trace) TraceMover(self, *(uint64_t*)Sym("g_GameClock"));
}
// End of a loop: turning round or starting the clock again, which the TU no longer does for this type; it only limits the position to 0..1.
void __fastcall WrapHook(uint8_t* self, void*) {
  if (!ByTime(self)) return g_wrap(self);
  float& pos = *(float*)(self + 0x64);
  pos = pos > 0 ? pos < 1 ? pos : 1 : 0;
}

// Most wall blobs (BhvTremor) rest until the blob before them wakes them: each names the next one, a place on its own way and a delay
// (TremorSyncData, 0x828135E0).
// The TU added a restart of the mover's clock to both switches of their state machine (0x827E5790 on, 0x827E5818 off -> 0x8234E860).
// Without it a blob starts somewhere on its way and wakes the next one a round (12 s) late: blobs were missing for whoever came by early.
ModFn g_blobOn, g_blobOff;
void RestartClock(uint8_t* control, bool on) {
  auto* holder = *(uint8_t**)(control + 8);
  if (!holder || !ByTime(holder + 0x10)) return;
  auto* clock = (uint64_t*)(holder + 0x10 + 0x70);
  uint64_t now = *(uint64_t*)Sym("g_GameClock");
  if (g_trace)
    Log("blob %08X %s now %.2f pos %.3f", PathId(holder + 0x10), on ? "on" : "off", Seconds(now), *(float*)(holder + 0x10 + 0x64));
  clock[0] = now;
  clock[1] = on ? ~0ull : now;
  clock[2] = 0;
  static int told;
  if (on && told++ < 60) Log("traps: blob on path %08x starts", PathId(holder + 0x10));
}
void __fastcall BlobOnHook(uint8_t* control, void*) {
  g_blobOn(control);
  RestartClock(control, true);
}
void __fastcall BlobOffHook(uint8_t* control, void*) {
  g_blobOff(control);
  RestartClock(control, false);
}

}  // namespace

void InstallTrapHooks() {
  g_trace = GetEnvironmentVariableA("UNSEALED_TRACE_MOVERS", nullptr, 0) != 0;
  static const uint8_t kCompute[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};     // push ebp; mov ebp, esp; and esp, -16
  static const uint8_t kWrap[] = {0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x46, 0x14};  // push ecx; push esi; mov esi, ecx; mov eax, [esi+0x14]
  g_wrap = (ModFn)Detour(Sym("ProgMod_Wrap"), (void*)&WrapHook, sizeof kWrap, kWrap);
  if (g_wrap) g_compute = (ModFn)Detour(Sym("ProgMod_Compute"), (void*)&ComputeHook, sizeof kCompute, kCompute);
  if (auto* control = (uintptr_t*)Sym("TremorControl_Vtbl"); control && g_compute) {  // can start, start, can stop, stop
    g_blobOn = (ModFn)control[1], g_blobOff = (ModFn)control[3];
    const void *on = (void*)&BlobOnHook, *off = (void*)&BlobOffHook;
    WriteMem((uintptr_t)&control[1], &on, 4);
    WriteMem((uintptr_t)&control[3], &off, 4);
  }
  Log("trap hooks: %s", g_compute && g_blobOn ? "ok" : "FAIL");
}
