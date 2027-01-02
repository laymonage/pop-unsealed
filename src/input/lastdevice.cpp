// The device that the player used last, for the prompts ([Controller] ButtonPrompts=auto, buttons.cpp).
//
// The game measures for each input device how long it has been idle: 0 while a key or button is down, the mouse moves, or a stick or trigger is out of its
// dead zone (0x4FAE90 for controllers), otherwise the seconds since then. So the device with the shortest time is the one used last. While both are in use
// nothing changes.
#include "input/lastdevice.h"
#include "core/log.h"
#include <cfloat>

namespace {

constexpr uint32_t kController = 2;  // kind of device

// Methods of a group of devices
typedef uint16_t(__thiscall* CountFn)(void* group);
typedef uint32_t(__thiscall* IdFn)(void* group, int index);  // 0: not there
typedef uint32_t(__thiscall* KindFn)(void* group, uint32_t id);
typedef float(__thiscall* IdleFn)(void* group, uint32_t id);  // seconds, below 0: not there
enum Method { kCount = 2, kId = 3, kKind = 6, kIdle = 9 };

int g_controller = -1;  // -1: nothing known yet

}  // namespace

void UpdateLastDevice(void* const* groups, int count) {
  float idle[2] = {FLT_MAX, FLT_MAX};  // keyboard and mouse, controllers
  for (int i = 0; i < count; i++) {
    void* group = groups[i];
    void* const* methods = *(void***)group;
    const int devices = ((CountFn)methods[kCount])(group);
    for (int k = 0; k < devices; k++) {
      const uint32_t id = ((IdFn)methods[kId])(group, k) & 0xffff;
      if (!id) continue;
      const float t = ((IdleFn)methods[kIdle])(group, id);
      float& least = idle[((KindFn)methods[kKind])(group, id) == kController];
      if (t >= 0 && t < least) least = t;
    }
  }
  int now = g_controller;
  if (idle[1] == FLT_MAX) now = 0;  // none connected, or unplugged
  else if (now < 0) now = 1;        // one is connected at the start
  else if (idle[1] != idle[0]) now = idle[1] < idle[0];
  if (now == g_controller) return;
  static int logged;  // the first switches are enough to see that it works
  if (logged++ < 6) Log("input: %s used last", now ? "controller" : "keyboard or mouse");
  g_controller = now;
}

bool ControllerUsedLast() { return g_controller > 0; }
