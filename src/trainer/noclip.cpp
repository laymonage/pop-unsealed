// Cheat Noclip (unsealed.ini [Trainer] NoclipKey): the Prince flies through walls, in the direction the camera looks.
//
// While it is on, his place is ours: every frame he is put there with the engine's own calls (MoveEntity), which move his body without looking at
// what is in between, and his speed is 0. Where the game moves him itself (GameMovesHim) it waits and then goes on from where he is.
//
// What he does (stand, fall, hang on a ledge or a bar, be saved by Elika) is a state machine of the game, which knows nothing of this: it caught
// every ledge on the way and kept him in that state. So it stands still while he flies, in its first state (on the ground), and goes on from there.
// Triggers in the level start a rescue past it, with an event (SaveMeEvent): that one is left out while he flies.
//
// The switch (NoclipSet) and the key are apart: a menu can use the same switch.
#include "trainer/trainer.h"
#include "trainer/controls.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace {

constexpr uint32_t kPathAnimationCamera = 0x1be0c83e;
constexpr int kGround = 4, kSaved = 0xf;  // ContextID of the game
constexpr float kSpeed = 10, kFast = 3;   // m/s, factor with Shift or the talk button
constexpr float kMoved = 3;               // m: the game itself has put him somewhere else
constexpr uint64_t kSecond = 30000;       // game clock

bool g_on;
const char* g_waits;  // on, but the game moves him: why
KeySwitch g_key;
float g_pos[3];
uint64_t g_last;

uint8_t* Object(uint8_t* handle) { return handle && *(uint32_t*)(handle + 8) & 0x10000000 ? *(uint8_t**)handle : nullptr; }
// Camera +0x10 position, +0x20 rotation (quaternion)
uint8_t* Camera() {
  auto* mgr = *(uint8_t**)Sym("g_CameraMgrPtr");
  return mgr ? Object(*(uint8_t**)(mgr + 0x4c)) : nullptr;
}

uint8_t* MoveMachine(uint8_t* e) {
  void* actor = ((void*(__thiscall*)(void*))Sym("Entity_GetActor"))(e);
  return actor ? ((uint8_t*(__thiscall*)(void*))(*(void***)actor)[64])(actor) : nullptr;
}
int MoveMode(uint8_t* machine) { return machine ? ((int(__thiscall*)(void*, int))Sym("Actor_MoveMode"))(machine, 1) : -1; }

// The state machine has six layers of 0xb8 bytes from +0x44 on, 1 is his movement. Its byte +0xa8 says that the state has changed since the last
// update, and the next update (0x9DC8E0) then leaves the layer out and clears it.
void HoldMachine(uint8_t* machine) { machine[0x44 + 0xb8 + 0xa8] = 1; }
// Back to the first state, as when he appears in the world. The game leaves the old one as usual, so he lets go of what he holds.
void ResetMachine(uint8_t* machine) {
  if (uintptr_t f = Sym("PrinceMove_Reset")) ((void(__thiscall*)(void*))f)(machine);
}

}  // namespace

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
  return MoveMode(MoveMachine(e)) == kSaved ? "a rescue" : nullptr;
}

namespace {
void Fly(uint8_t* e, float seconds) {
  auto* p = (float*)(e + 0x40);
  float d[3] = {p[0] - g_pos[0], p[1] - g_pos[1], p[2] - g_pos[2]};
  if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > kMoved * kMoved) {
    Log("noclip: the game moved the Prince by %.1f %.1f %.1f", d[0], d[1], d[2]);
    memcpy(g_pos, p, sizeof g_pos);
  }
  float right[3], forward[3];
  if (CameraAxes(right, forward)) {
    Controls c = ReadControls();
    float step = kSpeed * seconds * (c.fast ? kFast : 1);
    for (int i = 0; i < 3; i++) g_pos[i] += step * (c.x * right[i] + c.y * forward[i] + (i == 2 ? c.up : 0));
  }
  alignas(16) float to[4] = {g_pos[0], g_pos[1], g_pos[2], 1};
  uint8_t* body = fighters::Body(e);
  memset(body + 0x590, 0, 16);
  body[0x5d0] = 1;
  MoveEntity(e, to);
  if (uint8_t* machine = MoveMachine(e)) {
    if (int mode = MoveMode(machine); mode != kGround) {
      Log("noclip: ends his movement mode %d", mode);
      ResetMachine(machine);
    }
    HoldMachine(machine);
  }
}

}  // namespace

uint8_t* PrinceEntity() {
  auto* m = *(uint8_t**)Sym("g_PrincePtr");
  return m ? Object(*(uint8_t**)(m + 0x10)) : nullptr;
}

namespace {

// What happens to the actor +4 (its entity: +8) on a SaveMeEvent: +0x50 what to do, 1 = rescue him now, +0x54 why (SaveMeType; 4 = Tremor, in
// the shafts of the Water Tank). The game itself ignores it in some states, such as sliding down a wall, but not on the ground and in the air.
void*(__fastcall* g_onSaveMe)(uint8_t* self, void*, uint8_t* event);
void* __fastcall OnSaveMe(uint8_t* self, void* edx, uint8_t* event) {
  if (g_on && !g_waits && *(int*)(event + 0x50) == 1) {
    auto* actor = *(uint8_t**)(self + 4);
    if (actor && *(uint8_t**)(actor + 8) == PrinceEntity()) {
      Log("noclip: no rescue (type %d)", *(int*)(event + 0x54));
      return nullptr;
    }
  }
  return g_onSaveMe(self, edx, event);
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
  if (g_key.Pressed()) NoclipSet(!g_on);
  uint64_t now = *(uint64_t*)Sym("g_GameClock");
  if (now == g_last) return;  // this frame is done
  float seconds = now > g_last && now - g_last < kSecond / 10 ? (now - g_last) / (float)kSecond : 0;
  g_last = now;
  uint8_t* e = PrinceEntity();
  if (!e) {
    NoclipSet(false);
    return;
  }
  if (!g_on || GamePaused()) return;
  const char* why = GameMovesHim(e);
  if (why != g_waits) Log("noclip: %s %s", why ? "waits for" : "goes on after", why ? why : g_waits);
  if (g_waits && !why) memcpy(g_pos, e + 0x40, sizeof g_pos);
  g_waits = why;
  if (!why) Fly(e, seconds);
}

bool InstallNoclip() {
  if (!g_key.Load("NoclipKey")) return false;
  static const uint8_t kStart[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
  if (uintptr_t f = Sym("Prince_OnSaveMe")) g_onSaveMe = (decltype(g_onSaveMe))Detour(f, (void*)&OnSaveMe, sizeof kStart, kStart);
  if (!g_onSaveMe) Log("noclip: FAILED to keep the rescues off");
  return true;
}
