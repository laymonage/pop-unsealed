#include "trainer/controls.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include <windows.h>
#include <cmath>
#include <cstdint>

namespace {

// The game's actions, for keyboard and controller (notes/controller.md). The right mouse button (guard, slide down a wall) is 12 and 13, T (talk) is
// 10 and 11.
enum Action { kJump = 0, kTalk = 10, kTalk2 = 11, kGuard = 12, kGuard2 = 13, kMoveX = 16, kMoveY = 17, kLookX = 20, kLookY = 21 };

constexpr float kDeadZone = 0.2f;

bool Focus() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}
float Axis(int i, float dead) {
  for (int d = 0; d < 4; d++) {
    int32_t dev[5] = {0, 0, 0, 0, d};
    float v = ((float(__thiscall*)(void*, int, int))Sym("Input_Axis"))(dev, i, 0);
    if (fabsf(v) > dead) return v;
  }
  return 0;
}
// The game puts the right stick and the mouse into the same two values, but a stick says how fast to turn and a mouse how far. So the stick is asked
// here once more.
bool RightStick(float& x, float& y) {
  struct {
    DWORD packet;
    WORD buttons;
    BYTE triggers[2];
    SHORT leftX, leftY, rightX, rightY;
  } s;
  typedef DWORD(WINAPI * GetStateFn)(DWORD, void*);
  static auto get = (GetStateFn)GetProcAddress(GetModuleHandleA("xinput1_3.dll"), "XInputGetState");
  for (DWORD i = 0; get && i < 4; i++) {
    if (get(i, &s)) continue;
    x = s.rightX / 32767.0f, y = s.rightY / 32767.0f;
    if (fabsf(x) > kDeadZone || fabsf(y) > kDeadZone) return true;
  }
  return false;
}
bool Held(int action) {  // buttons; those of the mouse have no value in Axis
  for (int d = 0; d < 4; d++) {
    int32_t dev[5] = {0, 0, 0, 0, d};
    if (((uint32_t(__thiscall*)(void*, int, int))Sym("Input_Held"))(dev, action, 0) & 0xff) return true;
  }
  return false;
}

}  // namespace

bool GamePaused() {  // the pauses that are on: +8 list, +0xc their number
  auto* m = *(uint8_t**)Sym("g_PauseMgrPtr");
  return m && (*(uint32_t*)(m + 0xc) & 0x3fff);
}

Controls ReadControls() {
  Controls c = {};
  if (!Focus()) return c;
  c.x = Axis(kMoveX, kDeadZone), c.y = Axis(kMoveY, kDeadZone);
  c.up = (float)(Held(kJump) - (Held(kGuard) || Held(kGuard2)));
  if (!RightStick(c.lookX, c.lookY)) c.lookX = c.lookY = 0, c.mouseX = Axis(kLookX, 0), c.mouseY = Axis(kLookY, 0);
  c.fast = GetAsyncKeyState(VK_SHIFT) < 0 || Held(kTalk) || Held(kTalk2);
  return c;
}

bool KeySwitch::Load(const char* setting) {
  char key[32];
  ConfigText("Trainer", setting, key, sizeof key);
  if (!*key) return false;
  key_ = KeyCode(key);
  Log(key_ ? "trainer: %s=%s" : "trainer: %s=%s is not known, off", setting, key);
  return key_ != 0;
}
bool KeySwitch::Pressed() {
  bool down = key_ && Focus() && GetAsyncKeyState(key_) < 0, press = down && !down_;
  down_ = down;
  return press;
}
