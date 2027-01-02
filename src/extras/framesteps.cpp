// Movements that run too fast above 30 fps, and the slide down slopes, which is too slow there. Found by Luis Teheran (LuisText), https://github.com/laymonage/pop-unsealed/issues/2; some
// places are our own finds. Our own addition; notes/config.md, "Movements that count frames", lists the places and what was measured.
//
// The game multiplies nearly everything by the time of the frame, but some places count frames, as on the 360 with its 30 a second: a camera never
// moves less than a frame of 1/30 s is worth, a pendulum loses the same part of its swing in every frame. Here they get the part of 1/30 s that the
// frame really took: s = 30 * seconds, at most 1. At 30 fps and below s is 1 and the handler changes nothing.
//
// Real seconds, not the game's: in slow motion the 360 also counts whole frames. Only when the game's time runs faster than real (skipped cutscenes)
// does that count, so a long step of the game stays a whole one.
#include "extras/framesteps.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <immintrin.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace {

enum Kind {
  kFloor,  // the register holds the least step in frames: a whole one, or a part. k = the part of the way that is then made in one step, 0: none
  kFloorMax,  // the same where the register with the step is used instead (5E501B)
  kLoss,      // the register holds the part that is lost, or made up, in one frame
  kWhole,     // the register holds the least factor of a speed, which is 1 at 30 fps: 1, whatever the frame's time is
  kHold,      // ... one of two angles per frame, the other is at edi + 0x1A0: both 0 while PendulumHolds
};

struct Place {
  const char* symbol;
  const char* name;
  Kind kind;
  int reg;       // xmm
  float k;       // see Kind
  uint8_t size;  // whole instructions that are moved, 5 to 10 bytes, nothing relative
  uint8_t code[10];
  uint8_t known;  // bytes of `code` to compare, the rest are addresses
  unsigned hits;
  float last;
};

Place g_places[] = {
    {"Step_Camera1", "camera 5B4A9A", kFloor, 1, 0.2f, 8, {0xF3, 0x0F, 0x10, 0x0D}, 4},
    {"Step_Camera2", "camera 632142", kFloor, 2, 0.33f, 8, {0xF3, 0x0F, 0x10, 0x15}, 4},
    {"Step_Camera3", "camera 5E501B", kFloorMax, 1, 0.75f, 7, {0x0F, 0x2F, 0xE1, 0xF3, 0x0F, 0x10, 0x39}, 7},
    {"Step_Slide", "slide 6232EA", kWhole, 2, 0, 8, {0xF3, 0x0F, 0x10, 0x15}, 4},
    {"Step_Camera5", "camera 5E4E82", kLoss, 0, 0, 8, {0xF3, 0x0F, 0x10, 0x05}, 4},
    {"Step_Camera6", "camera 5E7E8B", kLoss, 2, 0, 8, {0xF3, 0x0F, 0x10, 0x15}, 4},
    {"Step_Camera7", "camera 5E7EE8", kLoss, 0, 0, 8, {0xF3, 0x0F, 0x10, 0x05}, 4},
    {"Step_Turn1", "turn 743D6D", kFloor, 0, 0, 8, {0xF3, 0x0F, 0x10, 0x05}, 4},
    {"Step_Turn2", "turn 742E2F", kFloor, 0, 0.2f, 8, {0xF3, 0x0F, 0x10, 0x05}, 4},
    {"Step_Turn3", "turn 7A4BEB", kFloor, 0, 0, 8, {0xF3, 0x0F, 0x10, 0x05}, 4},
    {"Step_Pendulum", "pendulum A81FEF", kHold, 0, 0, 5, {0xF3, 0x0F, 0x10, 0x4F, 0x3C}, 5},
};

float* g_gameSeconds;  // of this frame
float g_realSeconds;
bool g_on, g_test;

// What the thunk puts on the stack, from the lowest address.
struct Frame {
  float xmm[8][4];
  uint32_t edi, esi, ebp, esp, ebx, edx, ecx, eax, flags;
};

}  // namespace

float FrameStep() {
  float s = 30 * (*g_gameSeconds > g_realSeconds ? *g_gameSeconds : g_realSeconds);
  return s > 0 && s < 0.98f ? s : 1;  // 30 fps with its small variations counts as 1
}

static unsigned g_frame = 1;
unsigned FrameCount() { return g_frame; }

namespace {

// keep^s, for keep from 0 to 1. Not powf: the game may have values on the FPU's stack here.
float Power(float keep, float s) { return keep > 0 && keep < 1 ? _mm_cvtss_f32(_mm_pow_ps(_mm_set1_ps(keep), _mm_set1_ps(s))) : keep; }

void __cdecl Adjust(Place* p, Frame* f) {
  float& x = f->xmm[p->reg][0];
  p->hits++;
  p->last = x;
  if (!g_on) return;
  if (p->kind == kHold) {
    if (PendulumHolds()) x = *(float*)(f->edi + 0x1a0) = 0;
    return;
  }
  float s = FrameStep();
  if (s >= 1) return;
  switch (p->kind) {
    case kFloor:  // k * step is what 1/30 s would have left: 1 - (1 - k)^s
      x *= p->k ? (1 - Power(1 - p->k, s)) / p->k : s;
      break;
    case kFloorMax: {
      float least = (1 - Power(1 - p->k, s)) / p->k;
      if (x < least) x = least;
      f->flags |= 1;  // "above the least step": the game goes on to the limit at the top
      break;
    }
    case kLoss: x = 1 - Power(1 - x, s); break;
    case kWhole: x = 1; break;
  }
}

// The instructions of the place, then Adjust with all registers saved, then back.
bool Install(Place& p, uint8_t*& out) {
  uintptr_t at = Sym(p.symbol);
  if (!at || memcmp((void*)at, p.code, p.known)) {
    Log("frame steps: %s FAILED", p.symbol);
    return false;
  }
  uint8_t* start = out;
  auto put = [&](std::initializer_list<int> bytes) {
    for (int b : bytes) *out++ = (uint8_t)b;
  };
  auto put32 = [&](uint32_t v) { memcpy(out, &v, 4), out += 4; };
  memcpy(out, (void*)at, p.size), out += p.size;
  put({0x9C, 0x60, 0x81, 0xEC}), put32(128);                                                            // pushfd; pushad; sub esp, 128
  for (int i = 0; i < 8; i++) put({0x0F, 0x11, 0x44 | i << 3, 0x24, i * 16});                           // movups [esp+i*16], xmm<i>
  put({0x54, 0x68}), put32((uint32_t)&p), put({0xE8}), put32((uint32_t)&Adjust - (uint32_t)(out + 4));  // push esp; push p; call Adjust
  put({0x83, 0xC4, 8});                                                                                 // add esp, 8
  for (int i = 0; i < 8; i++) put({0x0F, 0x10, 0x44 | i << 3, 0x24, i * 16});                           // movups xmm<i>, [esp+i*16]
  put({0x81, 0xC4}), put32(128), put({0x61, 0x9D, 0xE9}),
      put32((uint32_t)(at + p.size) - (uint32_t)(out + 4));  // add esp, 128; popad; popfd; jmp
  uint8_t jump[10];
  memset(jump, 0x90, sizeof jump);
  jump[0] = 0xE9;
  int32_t to = (int32_t)((uintptr_t)start - (at + 5));
  memcpy(jump + 1, &to, 4);
  WriteMem(at, jump, p.size);
  return true;
}

// 61FC16: max(1, step) of a blend with 0.2
Place g_max = {"", "camera 61FC16"};
float __cdecl MaxHook(float least, float step) {
  g_max.hits++;
  g_max.last = step;
  float s = g_on ? FrameStep() : 1;
  if (s < 1) least *= (1 - Power(0.8f, s)) / 0.2f;
  return step > least ? step : least;
}

// Once a frame, before its time is set.
typedef void(__thiscall* ClockFn)(void* speeds);
ClockFn g_clock;
void __fastcall ClockHook(void* speeds, void*) {
  g_clock(speeds);
  // The game averages the last 15 frames (mode 3). That sum does not have this frame yet, which is a 15th of the average at most.
  auto* time = *(uint8_t**)Sym("g_ClockPtr");
  float seconds = 0;
  if (*(int*)time == 3)
    for (int i = 0; i < 15; i++) seconds += ((float*)(time + 0x5c))[i] / 15;
  g_realSeconds = seconds;
  if (!++g_frame) g_frame = 1;
  PendulumForget();
  ClothForget();
  if (!g_test) return;
  static DWORD next;
  static unsigned frames;
  frames++;
  DWORD now = GetTickCount();
  if (now < next) return;
  next = now + 2000;
  Log("steps: mode %d, %u frames, real %.5f, game %.5f, speed %.2f, step %.3f", *(int*)time, frames, seconds, *g_gameSeconds,
      *(float*)(time + 8), FrameStep());
  Log("steps: physics %.3f s", PhysicsSeconds());
  frames = 0;
  auto show = [](Place& p) {
    if (p.hits) Log("steps:   %-28s %6u, %g", p.name, p.hits, p.last);
    p.hits = 0;
  };
  for (auto& p : g_places) show(p);
  show(g_max);
}

}  // namespace

void InstallFrameSteps() {
  g_on = ConfigOn("Display", "FixHighFPS", true);
  g_test = GetEnvironmentVariableA("UNSEALED_TEST_STEPS", nullptr, 0) != 0;
  if (!g_on && !g_test) return;
  g_gameSeconds = (float*)Sym("g_FrameSeconds");
  uintptr_t clock = Sym("TimeMgr_UpdateCall"), max = Sym("Step_CameraMax");
  auto* code = (uint8_t*)VirtualAlloc(nullptr, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  if (!g_gameSeconds || !clock || !max || !code) {
    Log("frame steps: FAILED");
    return;
  }
  g_clock = (ClockFn)RedirectCall(clock, (void*)&ClockHook);
  if (!g_clock) return;
  int ok = RedirectCall(max, (void*)&MaxHook) != 0;
  for (auto& p : g_places) ok += Install(p, code);
  if (g_on && !InstallPendulum()) Log("frame steps: pendulum FAILED");
  if (g_on && !InstallCloth()) Log("frame steps: cloth FAILED");
  if (!InstallPhysics(g_on)) Log("frame steps: physics FAILED");
  Log("frame steps: %d of %d places%s", ok, (int)(sizeof g_places / sizeof *g_places) + 1, g_on ? "" : ", only counted");
}
