// The physics engine (Havok) above 60 fps, where it is too fast; part of Display.FixHighFPS, see framesteps.cpp and notes/config.md, "The physics engine".
//
// Once a frame the game steps it by the average of the last 500 frame times, at least 1/60 s and at most 1/20 s. That suits the 30 fps of the 360. At
// 164 fps a frame is shorter than the least step, and physics ran 2.7 times too fast. Here the least step is half of the frame's time, as it is at 30 fps.
//
// The average starts as 500 frames of 1/30 s, and a cutscene that is being skipped has frames of up to 0.5 s. Above 30 fps that took seconds to wear
// off, so after both the average starts from the frames that come.
#include "extras/framesteps.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr float kLeastStep = 1 / 60.f;
constexpr float kLongestFrame = 1 / 15.f;  // the clock never makes a longer one, only the skip does

struct PhysicsWorld {
  uint8_t pad[0x30];
  float times[500];
  float sum;
  uint32_t next;
  float step;  // the last one
};
static_assert(offsetof(PhysicsWorld, step) == 0x808);

typedef void(__thiscall* StepFn)(PhysicsWorld*, float seconds);
StepFn g_step;
float g_least = kLeastStep;  // read by the game's code
bool g_fix, g_skipped;
int g_restart;  // frames left in which the average is the frame's own time: as many as it holds, the first ones after a loading or a skip can be long
float g_done;  // seconds of physics since the last PhysicsSeconds()

void __fastcall StepHook(PhysicsWorld* world, void*, float seconds) {
  if (g_fix) {
    g_least = kLeastStep * FrameStep();
    bool skips = seconds > kLongestFrame * 1.01f, isNew = !world->next && world->step == 1 / 30.f;
    if (isNew || (g_skipped && !skips)) g_restart = 500;
    g_skipped = skips;
    if (g_restart && !skips) {
      g_restart--;
      for (float& t : world->times) t = seconds;
      world->sum = seconds * 500;
    }
  }
  g_step(world, seconds);
  g_done += world->step;
}

}  // namespace

float PhysicsSeconds() {
  float done = g_done;
  g_done = 0;
  return done;
}

bool InstallPhysics(bool fix) {
  auto* least = (uint8_t*)Sym("Physics_LeastStep");  // movss xmm1, [1/60]
  uintptr_t call = Sym("Physics_StepCall");
  if (!call || !least || memcmp(least, "\xF3\x0F\x10\x0D", 4) || **(float**)(least + 4) != kLeastStep) return false;
  g_step = (StepFn)RedirectCall(call, (void*)&StepHook);
  if (!g_step) return false;
  float* ours = &g_least;
  if (fix) WriteMem((uintptr_t)least + 4, &ours, 4);
  g_fix = fix;
  return true;
}
