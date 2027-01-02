// Draw distance (unsealed.ini [Display] DrawDistance = 100 to 1000, percent of the game's distances; 100, 0 or empty = as in the game). Our own
// addition.
//
// Objects: the graphics settings [0xF30D34] have two distances beyond which an object is not drawn at all: +0x8 (70 m) for those with bit 6 in their
// flags (entity +0x68), the small ones, and +0x1c (150 m) for those with bit 7. 0x46B170 asks for both with four calls of a function that returns the
// settings; these calls get a copy with larger numbers. The distances for casting shadows (+0xbc, +0xc0: 50 and 100 m) stay.
//
// Models: a LODSelector (class 51dc6b80) has up to five versions of a model, each with the distance up to which it is shown (+0x18, +0x28, ...; 20, 40,
// 80, 160 and 320 m unless the data says otherwise). 0x41B790 picks one for every picture. It multiplies the distance by a number of the view's
// graphics settings (+0x8c) that is always 1 and that nothing else reads; here it is multiplied by our number instead.
//
// Grass: every GrassPattern has the distances at which its grass begins to fade and is gone (+0x2c, +0x30; 60 and 80 m unless the data says
// otherwise). 0x4B88E0 copies them (+0x28, +0x2c) when it makes the grass that is drawn.
//
// Room: the renderer has stores of a fixed size for what it draws in a picture, among them 8192 draw commands of 128 bytes (+0x800) and 4096 packets of
// 0xE0 bytes (+0x8a0). When one is full, all further draws share one spare entry: they vanish or are drawn wrongly (issue 24: at 500 in the healed
// Construction Yard, at some angles of the camera). 0x4D0420 makes the stores; with farther distances both get four times the room.
#include "graphics/drawdistance.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

constexpr int kMax = 1000;
float g_scale = 1, g_inverse = 1;

typedef const float*(__cdecl* SettingsFn)();
SettingsFn g_settings;
constexpr int kSmall = 0x8 / 4, kMiddle = 0x1c / 4;
const float* __cdecl FartherSettings() {
  static float farther[kMiddle + 1];
  const float* own = g_settings();
  farther[kSmall] = own[kSmall] * g_scale;
  farther[kMiddle] = own[kMiddle] * g_scale;
  return farther;
}

typedef uint8_t*(__thiscall* MakeGrassFn)(uint8_t* grass, void* context, void* pattern);
MakeGrassFn g_makeGrass;
uint8_t* __fastcall MakeGrassHook(uint8_t* grass, void*, void* context, void* pattern) {
  g_makeGrass(grass, context, pattern);
  *(float*)(grass + 0x28) *= g_scale;
  *(float*)(grass + 0x2c) *= g_scale;
  return grass;
}

constexpr uint32_t kCommands = 0x2000, kPackets = 0x1000, kMoreRoom = 4;
// The numbers in the code of Renderer_MakeStores: capacities, and the sizes in bytes with the header of the array.
bool EnlargeStores() {
  static const struct {
    int at;
    uint32_t own, larger;
  } kNumbers[] = {
      {0x1D, kCommands, kCommands * kMoreRoom},
      {0x2A, kCommands * 0x80 + 4, kCommands * kMoreRoom * 0x80 + 4},
      {0x3D, kCommands, kCommands * kMoreRoom},
      {0x62, kPackets, kPackets * kMoreRoom},
      {0x70, kPackets * 0xE0 + 0x10, kPackets * kMoreRoom * 0xE0 + 0x10},
      {0x90, kPackets * 0xE0 + 0x10, kPackets * kMoreRoom * 0xE0 + 0x10},
      {0x9D, kPackets, kPackets * kMoreRoom},
      {0xA7, kPackets, kPackets * kMoreRoom},
  };
  uintptr_t make = Sym("Renderer_MakeStores");
  if (!make) return false;
  for (auto& n : kNumbers)
    if (*(uint32_t*)(make + n.at) != n.own) return false;
  for (auto& n : kNumbers) WriteMem(make + n.at, &n.larger, sizeof n.larger);
  return true;
}

}  // namespace

void InstallDrawDistance() {
  char text[16];
  ConfigText("Display", "DrawDistance", text, sizeof text);
  if (!*text || !strcmp(text, "0") || !strcmp(text, "100")) return;
  int percent = strspn(text, "0123456789") == strlen(text) ? atoi(text) : 0;
  if (percent < 100 || percent > kMax) {
    Log("draw distance: DrawDistance=%s is not a number from 100 to %d, left as in the game", text, kMax);
    return;
  }
  g_scale = percent / 100.0f;
  g_inverse = 1 / g_scale;
  // call settings; movss xmm0, [eax+8 or +0x1c], four times
  static const struct {
    int at;
    uint8_t field;
  } kCalls[] = {{0x7B, 8}, {0x8B, 8}, {0x9B, 0x1c}, {0xAB, 0x1c}};
  uintptr_t draw = Sym("Object_Draw");
  bool objects = draw != 0;
  for (auto& c : kCalls) {
    const uint8_t load[] = {0xF3, 0x0F, 0x10, 0x40, c.field};
    objects = objects && *(uint8_t*)(draw + c.at) == 0xE8 && !memcmp((void*)(draw + c.at + 5), load, sizeof load);
  }
  if (objects) {
    g_settings = (SettingsFn)(draw + kCalls[0].at + 5 + *(int32_t*)(draw + kCalls[0].at + 1));
    for (auto& c : kCalls) RedirectCall(draw + c.at, (void*)&FartherSettings);
  }
  // mulss xmm1, [eax+0x8c] -> mulss xmm1, [g_inverse]
  static const uint8_t kMultiply[] = {0xF3, 0x0F, 0x59, 0x88, 0x8C, 0, 0, 0};
  uintptr_t select = Sym("LODSelector_Select");
  bool models = select && !memcmp((void*)(select + 0xF6), kMultiply, sizeof kMultiply);
  if (models) {
    uint8_t code[8] = {0xF3, 0x0F, 0x59, 0x0D};
    const float* from = &g_inverse;
    memcpy(code + 4, &from, 4);
    WriteMem(select + 0xF6, code, sizeof code);
  }
  static const uint8_t kProlog[] = {0x83, 0xEC, 0x28, 0x53, 0x55};
  if (uintptr_t make = Sym("Grass_Make")) g_makeGrass = (MakeGrassFn)Detour(make, (void*)&MakeGrassHook, sizeof kProlog, kProlog);
  bool room = EnlargeStores();
  Log("draw distance: %d %%, objects %s, models %s, grass %s, room for draws %s", percent, objects ? "changed" : "NOT changed",
      models ? "changed" : "NOT changed", g_makeGrass ? "changed" : "NOT changed", room ? "changed" : "NOT changed");
}
