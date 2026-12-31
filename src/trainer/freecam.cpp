// Cheat FreeCam (unsealed.ini [Trainer] FreeCamKey): the camera flies on its own, the Prince stays where he is.
//
// The game's cameras are left alone. Once a frame 0x9F6050 takes position, rotation and angle of the active camera and hands them to the views, after
// the camera effects (0x9DF5E0): there our place is put in instead of the game's. The angle stays.
//
// Every frame the game writes what keyboard, mouse and controllers do into one state per player (0x5334F0). While the camera flies we read it first
// and then clear it, so the game sees that nothing is pressed, except pause. In the pause menu nothing is cleared.
//
// The switch (FreeCamSet) and the key are apart: a menu can use the same switch.
#include "trainer/trainer.h"
#include "trainer/controls.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr float kSpeed = 10, kFast = 3;  // m/s, factor
// Measured with the game's camera: a full stick to the side, and the mouse to the side and up.
constexpr float kTurn = 3.7f;              // radians per second
constexpr float kMouseX = 1, kMouseY = 2;  // radians per unit
constexpr float kSteepest = 1.5f;          // radians, a little less than straight up
constexpr int kPause = 9;                  // action

KeySwitch g_key;
bool g_on, g_placed;
float g_pos[3], g_yaw, g_pitch;

typedef void(__thiscall* ToViewFn)(void* effects, float* position, float* rotation, float* angle);
ToViewFn g_toView;
void __fastcall ToViewHook(void* effects, void*, float* position, float* rotation, float* angle) {
  g_toView(effects, position, rotation, angle);
  if (!g_on) return;
  if (!g_placed) {  // start where the game's camera is; it looks along its own y
    float x = rotation[0], y = rotation[1], z = rotation[2], w = rotation[3];
    float f[3] = {2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)};
    memcpy(g_pos, position, sizeof g_pos);
    g_yaw = atan2f(-f[0], f[1]);
    g_pitch = asinf(f[2] > 1 ? 1 : f[2] < -1 ? -1 : f[2]);
    g_placed = true;
  }
  memcpy(position, g_pos, sizeof g_pos);
  float sz = sinf(g_yaw / 2), cz = cosf(g_yaw / 2), sx = sinf(g_pitch / 2), cx = cosf(g_pitch / 2);
  rotation[0] = cz * sx, rotation[1] = sz * sx, rotation[2] = sz * cx, rotation[3] = cz * cx;
}

void Fly(const Controls& c, float seconds) {
  auto* options = *(uint8_t**)Sym("g_GameOptionsPtr");  // +0xe2 and +0xe3: invert the camera
  float invertX = options && options[0xe2] ? -1.0f : 1.0f, invertY = options && options[0xe3] ? -1.0f : 1.0f;
  g_yaw -= invertX * (c.lookX * kTurn * seconds + c.mouseX * kMouseX);
  g_pitch += invertY * (c.lookY * kTurn * seconds + c.mouseY * kMouseY);
  if (g_pitch > kSteepest) g_pitch = kSteepest;
  if (g_pitch < -kSteepest) g_pitch = -kSteepest;
  float step = kSpeed * seconds * (c.fast ? kFast : 1), cy = cosf(g_yaw), sy = sinf(g_yaw), cp = cosf(g_pitch);
  g_pos[0] += step * (c.x * cy - c.y * sy * cp);
  g_pos[1] += step * (c.x * sy + c.y * cy * cp);
  g_pos[2] += step * (c.y * sinf(g_pitch) + c.up);
}

// Input manager +4: +0x24 players, +0x28 their number. Player: +0x10 and +0x20 buttons of the last and of this frame, +0x150 values, 32 floats,
// +0x5a8 the mouse once more, which is what the game's camera reads.
void Clear(uint8_t* manager) {
  auto* m = *(uint8_t**)(manager + 4);
  if (!m) return;
  for (uint32_t i = 0; i < (*(uint32_t*)(m + 0x28) & 0x3fff); i++) {
    uint8_t* p = (*(uint8_t***)(m + 0x24))[i];
    if (!p) continue;
    for (int a = 0; a < 16; a++)
      if (a != kPause) p[0x10 + a] = p[0x20 + a] = 0;
    memset(p + 0x150, 0, 32 * 4);
    memset(p + 0x5a8, 0, 2 * 4);
  }
}

typedef void(__thiscall* InputFn)(uint8_t* manager);
InputFn g_input;
void __fastcall InputHook(uint8_t* manager, void*) {
  g_input(manager);
  static LARGE_INTEGER last, freq;
  LARGE_INTEGER t;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&t);
  float seconds = (t.QuadPart - last.QuadPart) / (float)freq.QuadPart;
  last = t;
  if (g_on && !PrinceEntity()) FreeCamSet(false);  // back in the main menu, which needs the keys
  if (!g_on || GamePaused()) return;
  Controls c = ReadControls();
  if (g_placed && seconds < 0.1f) Fly(c, seconds);
  Clear(manager);
}

}  // namespace

bool FreeCamOn() { return g_on; }

void FreeCamSet(bool on) {
  if (on == g_on || (on && !PrinceEntity())) return;
  g_placed = false;
  g_on = on;
  Log("trainer: free camera %s", on ? "on" : "off");
}

void FreeCamTick() {
  if (g_key.Pressed()) FreeCamSet(!g_on);
}

bool InstallFreeCam() {
  if (!g_key.Load("FreeCamKey")) return false;
  uintptr_t view = Sym("Camera_ToViewCall"), input = Sym("Input_UpdateCall");
  if (view && input) {
    g_input = (InputFn)RedirectCall(input, (void*)&InputHook);
    g_toView = (ToViewFn)RedirectCall(view, (void*)&ToViewHook);
  }
  if (!g_input || !g_toView) Log("trainer: free camera FAILED");
  return g_input && g_toView;
}
