// Frame rate limit (unsealed.ini [Display] MaxFPS; 0 or empty = none). Our own addition.
//
// The engine has a limiter (Engine_UpdateTime, 0x8464A4), but only in the clock modes 0 and 1, and it keeps a processor core busy. The game runs in
// mode 3: real time, averaged over 15 frames. So the wait is ours, at the start of that function, before it reads the clock: the time waited belongs to
// the frame, and the mode stays as it is.
#include "graphics/framelimit.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <timeapi.h>
#include <cstdlib>
#include <cstring>
#pragma comment(lib, "winmm.lib")

namespace {

constexpr int kMin = 20, kMax = 1000;  // the clock takes a frame for 1/15 s at most: below that the game would run slowly

typedef void(__thiscall* ClockFn)(void* time);
ClockFn g_clock;
LONGLONG g_freq, g_frame, g_next;  // ticks: per second, per frame, start of the next frame

LONGLONG Now() {
  LARGE_INTEGER t;
  QueryPerformanceCounter(&t);
  return t.QuadPart;
}

void __fastcall ClockHook(void* time, void*) {
  LONGLONG now = Now();
  while (now < g_next) {
    if (g_next - now > g_freq / 500) Sleep(1);  // may take up to 2 ms; the rest is waited for without it
    else YieldProcessor();
    now = Now();
  }
  g_next = now - g_next > g_frame ? now + g_frame : g_next + g_frame;  // late by more than a frame: do not catch up
  g_clock(time);
}

}  // namespace

void InstallFrameLimit() {
  char text[16];
  ConfigText("Display", "MaxFPS", text, sizeof text);
  if (!*text || !strcmp(text, "0")) return;
  int fps = strspn(text, "0123456789") == strlen(text) ? atoi(text) : 0;
  if (fps < kMin || fps > kMax) {
    Log("frame limit: MaxFPS=%s is not a number from %d to %d, no limit", text, kMin, kMax);
    return;
  }
  LARGE_INTEGER f;
  QueryPerformanceFrequency(&f);
  g_freq = f.QuadPart;
  g_frame = g_freq / fps;
  uintptr_t site = Sym("TimeMgr_UpdateCall");
  if (site) g_clock = (ClockFn)RedirectCall(site, (void*)&ClockHook);
  if (g_clock) timeBeginPeriod(1);  // else Sleep(1) may take 16 ms
  Log("frame limit: %d fps%s", fps, g_clock ? "" : ", NOT hooked");
}
