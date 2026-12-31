// Cheat Noclip (unsealed.ini [Trainer]): the Prince flies through walls, in the direction the camera looks.
//
// While it is on, his place is ours: every frame he is put there with the engine's own calls (MoveEntity), which move his body without looking at
// what is in between, and his speed is 0. Where the game moves him itself (GameMovesHim) it waits and then goes on from where he is.
//
// The switch (NoclipSet) and the key are apart: a menu can use the same switch.
#include "trainer/trainer.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr uint32_t kPathAnimationCamera = 0x1be0c83e;
constexpr int kSaved = 0xf;
constexpr float kSpeed = 10, kFast = 3;  // m/s, factor with Shift or the talk button
constexpr float kMoved = 3;              // m: the game itself has put him somewhere else
constexpr uint64_t kSecond = 30000;      // game clock
// The game's actions, for keyboard and controller. The right mouse button (guard, slide down a wall) is 12 and 13, T (talk) is 10 and 11.
enum Action { kJump = 0, kTalk = 10, kTalk2 = 11, kGuard = 12, kGuard2 = 13, kMoveX = 16, kMoveY = 17 };

bool g_on;
const char* g_waits;  // on, but the game moves him: why
int g_key;
float g_pos[3];
uint64_t g_last;

uint8_t* Object(uint8_t* handle) { return handle && *(uint32_t*)(handle + 8) & 0x10000000 ? *(uint8_t**)handle : nullptr; }
uint8_t* PrinceEntity() {
  auto* m = *(uint8_t**)Sym("g_PrincePtr");
  return m ? Object(*(uint8_t**)(m + 0x10)) : nullptr;
}
bool Focus() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}
bool Down(int key) { return GetAsyncKeyState(key) < 0; }

float Axis(int i) {  // -1 to 1
  for (int d = 0; d < 4; d++) {
    int32_t dev[5] = {0, 0, 0, 0, d};
    float v = ((float(__thiscall*)(void*, int, int))Sym("Input_Axis"))(dev, i, 0);
    if (fabsf(v) > 0.2f) return v;
  }
  return 0;
}
bool Held(int action) {  // buttons; those of the mouse have no value in Axis
  for (int d = 0; d < 4; d++) {
    int32_t dev[5] = {0, 0, 0, 0, d};
    if (((uint32_t(__thiscall*)(void*, int, int))Sym("Input_Held"))(dev, action, 0) & 0xff) return true;
  }
  return false;
}
// Camera +0x10 position, +0x20 rotation (quaternion)
uint8_t* Camera() {
  auto* mgr = *(uint8_t**)Sym("g_CameraMgrPtr");
  return mgr ? Object(*(uint8_t**)(mgr + 0x4c)) : nullptr;
}
bool CameraAxes(float (&right)[3], float (&forward)[3]) {
  uint8_t* c = Camera();
  if (!c) return false;
  auto* q = (float*)(c + 0x20);
  float x = q[0], y = q[1], z = q[2], w = q[3];
  right[0] = 1 - 2 * (y * y + z * z), right[1] = 2 * (x * y + w * z), right[2] = 2 * (x * z - w * y);
  forward[0] = 2 * (x * y - w * z), forward[1] = 1 - 2 * (x * x + z * z), forward[2] = 2 * (y * z + w * x);
  return true;
}

// The game moves the Prince itself: in a fight, in a cutscene (its camera follows a path), while Elika saves him (movement mode 0xf).
const char* GameMovesHim(uint8_t* e) {
  uint8_t* m = fighters::DuelMgr();
  if (m && *(int*)(m + 0x34) == 0) return "a fight";
  if (uint8_t* c = Camera()) {
    auto* cls = ((ClassDesc * (__thiscall*)(void*))(*(void***)c)[5])(c);
    if (cls && cls->id == kPathAnimationCamera) return "a scene";
  }
  void* actor = ((void*(__thiscall*)(void*))Sym("Entity_GetActor"))(e);
  void* mc = actor ? ((void*(__thiscall*)(void*))(*(void***)actor)[64])(actor) : nullptr;
  if (mc && ((int(__thiscall*)(void*, int))Sym("Actor_MoveMode"))(mc, 1) == kSaved) return "a rescue";
  return nullptr;
}

void Fly(uint8_t* e, float seconds) {
  auto* p = (float*)(e + 0x40);
  float d[3] = {p[0] - g_pos[0], p[1] - g_pos[1], p[2] - g_pos[2]};
  if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kMoved * kMoved) {
    Log("noclip: the game moved the Prince by %.1f %.1f %.1f", d[0], d[1], d[2]);
    memcpy(g_pos, p, sizeof g_pos);
  }
  float right[3], forward[3];
  if (CameraAxes(right, forward) && Focus()) {
    float x = Axis(kMoveX), y = Axis(kMoveY), up = (float)(Held(kJump) - (Held(kGuard) || Held(kGuard2)));
    float step = kSpeed * seconds * (Down(VK_SHIFT) || Held(kTalk) || Held(kTalk2) ? kFast : 1);
    for (int i = 0; i < 3; i++) g_pos[i] += step * (x * right[i] + y * forward[i] + (i == 2 ? up : 0));
  }
  alignas(16) float to[4] = {g_pos[0], g_pos[1], g_pos[2], 1};
  uint8_t* body = fighters::Body(e);
  memset(body + 0x590, 0, 16);
  body[0x5d0] = 1;
  MoveEntity(e, to);
}

}  // namespace

bool NoclipOn() { return g_on; }

void NoclipSet(bool on) {
  uint8_t* e = PrinceEntity();
  if (on == g_on || (on && !e)) return;
  g_on = on;
  g_waits = nullptr;
  if (on) memcpy(g_pos, e + 0x40, sizeof g_pos);
  Log("trainer: noclip %s", on ? "on" : "off");
}

void NoclipTick() {
  static bool was;
  bool down = g_key && Focus() && Down(g_key);
  if (down && !was) NoclipSet(!g_on);
  was = down;
  uint64_t now = *(uint64_t*)Sym("g_GameClock");
  if (now == g_last) return;  // this frame is done, or the game is paused
  float seconds = now > g_last && now - g_last < kSecond / 10 ? (now - g_last) / (float)kSecond : 0;
  g_last = now;
  uint8_t* e = PrinceEntity();
  if (!e) {
    NoclipSet(false);
    return;
  }
  if (!g_on) return;
  const char* why = GameMovesHim(e);
  if (why != g_waits) Log("noclip: %s %s", why ? "waits for" : "goes on after", why ? why : g_waits);
  if (g_waits && !why) memcpy(g_pos, e + 0x40, sizeof g_pos);
  g_waits = why;
  if (!why) Fly(e, seconds);
}

void InstallNoclip() {
  char key[32];
  ConfigText("Trainer", "NoclipKey", key, sizeof key);
  g_key = KeyCode(key);
  if (!g_key) {
    if (*key) Log("trainer: NoclipKey=%s is not known, F5 is used", key);
    g_key = VK_F5;
  }
  Log("trainer: noclip ready, key %02x", g_key);
}
