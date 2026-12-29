// Anisotropic filter (unsealed.ini [Display] AnisotropicFiltering = 2, 4, 8 or 16; 0 or empty = as in the game). Our own addition.
//
// Every shader brings a word with the state of each of its samplers: bits 0..11 addressing, 16..19 mag, 20..23 min, 24..27 mip filter. Most material
// textures ask for the anisotropic min filter there; how many samples it may take is set for all samplers together: by 0x48C950 whenever a world is set
// up (0x490860), from that world's graphics settings ([0xF30D34]+0x30: 4), and again by 0x487120 when the Direct3D device is reset.
// The goo (ekgoo.fx) and the layered materials of shader family 0x0D ask for plain linear filters. Their word is always 0x2220111 (all linear, wrapped),
// which besides them only the map of the distortion effect has; it gets the anisotropic filter as well. Shadow maps, post effects, videos and cube maps
// have other words and stay as they are.
#include "graphics/texfilter.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kLinearWrap = 0x2220111, kAnisoWrap = 0x2320111;

typedef void(__thiscall* ApplyFn)(void* device, int sampler, const uint32_t* state);
ApplyFn g_apply;
void __fastcall ApplyHook(void* device, void*, int sampler, const uint32_t* state) {
  g_apply(device, sampler, *state == kLinearWrap ? &kAnisoWrap : state);
}

typedef void(__thiscall* SetMaximumFn)(void* renderer, bool on, int samples);
SetMaximumFn g_setMaximum;
int g_samples;
void __fastcall SetMaximumHook(void* renderer, void*, bool on, int) { g_setMaximum(renderer, on, g_samples); }

}  // namespace

void InstallTextureFilter() {
  char text[16];
  ConfigText("Display", "AnisotropicFiltering", text, sizeof text);
  if (!*text || !strcmp(text, "0")) return;
  uint32_t n = atoi(text);
  if (strspn(text, "0123456789") != strlen(text) || (n != 2 && n != 4 && n != 8 && n != 16)) {
    Log("texture filter: AnisotropicFiltering=%s is not 2, 4, 8 or 16, left as in the game", text);
    return;
  }
  // movzx ecx, byte [maximum] -> mov ecx, n; nop
  uintptr_t at = Sym("Samplers_SetDefaults");
  static const uint8_t kLoad[] = {0x0F, 0xB6, 0x0D};
  if (!at || memcmp((void*)(at + 0x2C), kLoad, sizeof kLoad)) {
    Log("texture filter: NOT changed");
    return;
  }
  uint8_t code[7] = {0xB9, 0, 0, 0, 0, 0x66, 0x90};
  memcpy(code + 1, &n, 4);
  WriteMem(at + 0x2C, code, sizeof code);
  static const uint8_t kSetProlog[] = {0x80, 0x7C, 0x24, 0x04, 0x00};
  g_samples = (int)n;
  if (uintptr_t set = Sym("Samplers_SetMaximum"))
    g_setMaximum = (SetMaximumFn)Detour(set, (void*)&SetMaximumHook, sizeof kSetProlog, kSetProlog);
  if (!g_setMaximum) {
    Log("texture filter: NOT changed");
    return;
  }
  static const uint8_t kProlog[] = {0x53, 0x56, 0x8B, 0x74, 0x24, 0x10};
  if (uintptr_t apply = Sym("Sampler_Apply")) g_apply = (ApplyFn)Detour(apply, (void*)&ApplyHook, sizeof kProlog, kProlog);
  Log("texture filter: anisotropic %u%s", n, g_apply ? "" : ", only where the game has it");
}
