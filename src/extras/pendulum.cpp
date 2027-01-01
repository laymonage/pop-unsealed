// Hair, loose cloth, and straps above 30 fps: PendulumBoneModifier runs in steps of 1/30 s, and the frames in between show a pose between two steps.
// Part of Display.FixHighFPS, see framesteps.cpp.
//
// Its update (GOG 0xA81AB0) counts frames in several places: a speed that is an angle per frame, a part of it lost per frame, turns that are left out if
// they are small in one frame, and a speed taken from the place of the last frame, which a cut of the camera turns into a hard push. Correcting each by the
// time of the frame left clothes in mid-air, so the update itself is run as at 30 fps.
//
// The object: +0x120 result (matrix, also read by the next update), +0x160 place, +0x170 speed of the place, +0x180 rotation above it, +0x190 own rotation,
// +0x1A0 and +0x1A4 angles per frame. Between two frames the object holds the state of the last step.
#include "extras/framesteps.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace {

struct State {  // what an update changes, from +0x160 on
  float place[4], speed[4], above[4], rotation[4], angles[2];
};
struct Bone {
  unsigned frame;   // the last one in which it was updated
  float part;       // of the step that has begun, 0 to 1
  float place[4];   // in the last frame
  float before[4];  // own rotation one step earlier
  float result[16];
  State state;
};

std::unordered_map<uint8_t*, Bone> g_bones;
SRWLOCK g_lock = SRWLOCK_INIT;  // the bones are updated on several threads, each bone on one at a time
float g_seconds;                // read by the update instead of the frame's time; the same for all bones of a frame
thread_local bool t_hold;       // the update only shows a pose: nothing moves
thread_local bool t_silent;     // ... only makes a step: nothing is shown

typedef void(__thiscall* UpdateFn)(uint8_t* bone, const float* parent, int a, void* pose);
UpdateFn g_update;
typedef void(__thiscall* ShowFn)(uint8_t* bone, void* pose, void* to, void* result, int a);
ShowFn g_show;

void __fastcall ShowHook(uint8_t* bone, void*, void* pose, void* to, void* result, int a) {
  if (!t_silent) g_show(bone, pose, to, result, a);
}

void __fastcall UpdateHook(uint8_t* bone, void*, const float* parent, int a, void* pose) {
  const float s = FrameStep();
  auto* state = (State*)(bone + 0x160);
  auto* result = (float*)(bone + 0x120);
  const unsigned frame = FrameCount();
  AcquireSRWLockExclusive(&g_lock);
  Bone& b = g_bones[bone];
  ReleaseSRWLockExclusive(&g_lock);
  if (s >= 1) {
    b.frame = 0;
    g_seconds = *(float*)Sym("g_FrameSeconds");
    return g_update(bone, parent, a, pose);
  }
  g_seconds = *(float*)Sym("g_FrameSeconds") / s;
  const float* place = parent + 12;
  if (!b.frame || frame - b.frame > 1 || memcmp(&b.state, state, sizeof(State))) {  // new, or not updated for a while
    b.part = 0;
    memcpy(b.place, place, sizeof b.place);
    memcpy(b.before, state->rotation, sizeof b.before);
    memcpy(b.result, result, sizeof b.result);
  } else if (frame != b.frame) {
    b.part += s;
  }
  b.frame = frame;
  if (b.part >= 1) {
    b.part -= 1;
    alignas(16) float then[16];  // at the end of the step
    memcpy(then, parent, sizeof then);
    for (int i = 0; i < 3; i++) then[12 + i] = place[i] + (b.place[i] - place[i]) * (b.part / s);
    memcpy(b.before, state->rotation, sizeof b.before);
    memcpy(result, b.result, sizeof b.result);
    t_silent = true;
    g_update(bone, then, a, pose);
    t_silent = false;
    memcpy(b.result, result, sizeof b.result);
  }
  memcpy(b.place, place, sizeof b.place);
  b.state = *state;

  float *to = b.state.rotation, *now = state->rotation, same = 0, length = 0;
  for (int i = 0; i < 4; i++) same += b.before[i] * to[i];
  for (int i = 0; i < 4; i++) now[i] = b.before[i] * (1 - b.part) + (same < 0 ? -to[i] : to[i]) * b.part, length += now[i] * now[i];
  length = sqrtf(length);
  for (int i = 0; i < 4; i++) now[i] = length > 0 ? now[i] / length : to[i];
  t_hold = true;
  g_update(bone, parent, a, pose);
  t_hold = false;
  *state = b.state;
}

}  // namespace

bool PendulumHolds() { return t_hold; }

void PendulumForget() {  // once a frame, while no bone is updated
  if (g_bones.size() < 4096) return;
  for (auto i = g_bones.begin(); i != g_bones.end();) i = FrameCount() - i->second.frame > 1 ? g_bones.erase(i) : std::next(i);
}

bool InstallPendulum() {
  auto* update = (uint8_t*)Sym("PendulumBone_Update");
  static const uint8_t kProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  static const uint8_t kSeconds[] = {0xF3, 0x0F, 0x10, 0x0D};             // movss xmm1, [frame's time]
  constexpr int kSecondsAt = 0x64, kShowAt = 0xB46;
  float* frameSeconds = (float*)Sym("g_FrameSeconds");
  if (!update || memcmp(update + kSecondsAt, kSeconds, sizeof kSeconds) || *(float**)(update + kSecondsAt + 4) != frameSeconds ||
      update[kShowAt] != 0xE8)
    return false;
  g_update = (UpdateFn)Detour((uintptr_t)update, (void*)&UpdateHook, sizeof kProlog, kProlog);
  if (!g_update) return false;
  g_show = (ShowFn)RedirectCall((uintptr_t)update + kShowAt, (void*)&ShowHook);
  float* seconds = &g_seconds;
  WriteMem((uintptr_t)update + kSecondsAt + 4, &seconds, sizeof seconds);
  return g_show != nullptr;
}
