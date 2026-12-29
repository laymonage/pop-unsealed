// Field of view (unsealed.ini [Display] FOVScale = 50 to 200, percent of the game's angle; 100, 0 or empty = as in the game). Our own addition.
//
// Every camera has its own vertical angle (+0x34, radians; 0.768 = 44 degrees for the usual one behind the Prince). Once a frame 0x9F6050 takes
// position, rotation and angle of the active camera ([camera manager]+0x4c), lets the camera effects change them (0x9DF5E0, called only there) and
// writes them to the views. Picture and culling both use the view's projection, so the angle is scaled right after the effects. The cameras
// themselves are not changed: nothing in the game logic sees the setting.
//
// Only cameras of normal play are scaled. Cutscenes (PathAnimationCamera), fights (LookAtTarget..., Duel..., InsertCamera), fixed views, healing and
// the map have classes of their own and keep the angle they were made for. Between two cameras a transition is active, a camera too: its angle
// goes from one to the other by a curve (0x8E0400), and the scale follows the same curve.
#include "graphics/fov.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int kMin = 50, kMax = 200;
constexpr float kWidest = 2.4f;  // radians, 137 degrees: the projection breaks down towards 180
constexpr uint32_t kTransition = 0x237ec0c7;
constexpr uint32_t kPlay[] = {
    0x620da5e1,  // FreeRoamingCamera: running, walls, leaning
    0xd555bd2a,  // MovementCompensationCamera: cracks, climbing
    0x93fe6bb7,  // ColumnCamera
    0x46df5e93,  // AxisCamera
    0x6494543a,  // SplineCamera: zones that lead the camera
    0x58f2417b,  // SplinePointAxisCamera
};

// Cameras of these classes that only a scene of the main game uses, the same ids on Steam and GOG (found by going through the data). DE3_CamZone_004
// (7aa3c336) is left out: a scene and normal play share it. The Epilogue has none.
constexpr uint32_t kSceneCameras[] = {0x4d1e529d, 0x7139d5e5, 0x72e9b702, 0x89b91be9, 0x89f91416, 0x902ba3ee,
                                      0x9a344001, 0x9df9d075, 0xb101d4a0, 0xb4504ae6, 0xd88e5575};

uint8_t** g_manager;
float g_scale;

bool IsA(void* o, uint32_t cls) {
  auto* d = ((ClassDesc * (__thiscall*)(void*))(*(void***)o)[5])(o);
  for (; d; d = d->parent)
    if (d->id == cls) return true;
  return false;
}

// How far the transitions of the last frames have come.
struct Progress {
  uint8_t* transition;
  float value;
} g_progress[8];
int g_next;

typedef float(__cdecl* CurveFn)(float time, const void* curve);
CurveFn g_curve;
typedef void(__thiscall* BlendFn)(uint8_t* transition, float time, void* out);
BlendFn g_blend;
void __fastcall BlendHook(uint8_t* transition, void*, float time, void* out) {
  g_blend(transition, time, out);
  Progress* p = nullptr;
  for (auto& e : g_progress)
    if (e.transition == transition) p = &e;
  if (!p) p = &g_progress[g_next++ % 8];
  *p = {transition, g_curve(time, transition + 0x204)};
}

float ScaleOf(uint8_t* handle, int depth = 0) {  // handle: +0 object, +8 bit 0x10000000 loaded, +0xc object id
  uint8_t* camera = handle && *(uint32_t*)(handle + 8) & 0x10000000 ? *(uint8_t**)handle : nullptr;
  if (!camera) return 1;
  if (IsA(camera, kTransition)) {  // +0x13c from, +0x140 to; either may be a transition that was interrupted
    if (depth > 4) return 1;
    float to = ScaleOf(*(uint8_t**)(camera + 0x140), depth + 1);
    for (auto& e : g_progress)
      if (e.transition == camera) {
        float from = ScaleOf(*(uint8_t**)(camera + 0x13c), depth + 1);
        return from + (to - from) * e.value;
      }
    return to;  // a cut
  }
  for (uint32_t id : kSceneCameras)
    if (*(uint32_t*)(handle + 0xc) == id) return 1;
  for (uint32_t cls : kPlay)
    if (IsA(camera, cls)) return g_scale;
  return 1;
}

typedef void(__thiscall* ToViewFn)(void* effects, void* position, void* rotation, float* angle);
ToViewFn g_toView;
void __fastcall ToViewHook(void* effects, void*, void* position, void* rotation, float* angle) {
  g_toView(effects, position, rotation, angle);
  float s = ScaleOf(*(uint8_t**)(*g_manager + 0x4c));
  if (s != 1 && *angle < kWidest) *angle = *angle * s < kWidest ? *angle * s : kWidest;
}

}  // namespace

void InstallFieldOfView() {
  char text[16];
  ConfigText("Display", "FOVScale", text, sizeof text);
  if (!*text || !strcmp(text, "0") || !strcmp(text, "100")) return;
  int percent = strspn(text, "0123456789") == strlen(text) ? atoi(text) : 0;
  if (percent < kMin || percent > kMax) {
    Log("field of view: FOVScale=%s is not a number from %d to %d, left as in the game", text, kMin, kMax);
    return;
  }
  g_scale = percent / 100.0f;
  g_manager = (uint8_t**)Sym("g_CameraMgrPtr");
  g_curve = (CurveFn)Sym("Curve_Evaluate");
  static const uint8_t kProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
  uintptr_t blend = Sym("CameraTransition_Blend"), view = Sym("Camera_ToView");
  if (g_manager && g_curve && blend && view) g_blend = (BlendFn)Detour(blend, (void*)&BlendHook, sizeof kProlog, kProlog);
  if (g_blend) g_toView = (ToViewFn)Detour(view, (void*)&ToViewHook, sizeof kProlog, kProlog);
  Log("field of view: %s%d %%", g_toView ? "" : "NOT changed, wanted ", percent);
}
