// Single post effects off, and an unused one on (unsealed.ini [Effects], see kEffects, Outlines and AssassinFilter). Our own addition.
//
// The post effects of a frame come from one settings object, a block of values with a switch for each effect. One function draws them in a fixed order
// and tests each switch (from 0xAFB33B on). Before that 0xAEDBC0 counts the effects that are on, since the last one has to draw into the final picture:
// both must agree. An effect gets an unconditional jump over it in both places; the settings themselves are not changed.
//
// The outlines of the characters are no post effect: a material with an OutlineExtend that is on (+0x48) is drawn a second time, larger and inside out.
// Its virtual function +0x40 registers that drawing when a mesh is set up; ours does nothing, as the game's does when the outline is off.
//
// AssassinFilter is a pass that the game never uses (named after Assassin's Creed, the same engine): less colour, a tint, more contrast. Its values are set (desaturation +0xa8,
// opacity +0xac, tint +0xb0), but it is off, and its shader is missing in the PC's cache. We bring one that does the same and keeps the alpha channel.
#include "graphics/posteffects.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/shadercache.h"
#include <cstdint>
#include <cstring>

namespace {

struct Effect {
  const char* key;
  uint32_t flag;  // switch in the settings object
  int draw;       // its test, from PostEffects_DepthOfFieldTest on
  int count;      // its test in PostEffects_Count, 0 = not counted
};
constexpr Effect kEffects[] = {
    {"DepthOfField", 0x4fc, 0, 0x9B},     // DepthOfFieldSettings
    {"Bloom", 0xc4, -0x133, 0x38},        // BlurredMaskSettings
    {"RadialBlur", 0x1b4, -0x108, 0x44},  // RadialBlurSettings
    {"EdgeLines", 0x2b0, -0x2B, 0x8F},    // PrinceOfPersiaSettings
    {"Vignette", 0x2e8, 0xAB, 0},         // TextureOverlaySettings, the first of two
};
constexpr Effect kAssassin = {"AssassinFilter", 0xa4, -0x159, 0x2C};
constexpr uint32_t kAssassinFamily = 0x29;

const char kAssassinShader[] = R"(
texture g_Texture;
sampler2D PointSamplingSampler = sampler_state { texture = (g_Texture); };
float g_DesaturateIntensity;
float4 g_TintOpacity;  // rgb tint, a opacity
void VSMain(float4 pos : POSITION0, float2 uv : TEXCOORD0, out float4 outPos : POSITION, out float2 outUv : TEXCOORD0) {
  outPos = pos;
  outUv = uv;
}
float4 PSMain(float2 uv : TEXCOORD0) : COLOR {
  float4 src = tex2D(PointSamplingSampler, uv);
  float grey = dot(src.rgb, float3(0.2125, 0.7154, 0.0721));
  float3 top = lerp(src.rgb, grey, g_DesaturateIntensity) * g_TintOpacity.rgb;
  float3 overlay = src.rgb < 0.5 ? 2 * src.rgb * top : 1 - 2 * (1 - src.rgb) * (1 - top);
  return float4(lerp(src.rgb, overlay, g_TintOpacity.a), src.a);
}
)";

// cmp byte [settings+flag], 0; je (settings: ebx where they are drawn, edi in the count)
bool IsTest(uintptr_t at, uint8_t reg, uint32_t flag) {
  uint8_t code[8] = {0x80, reg, 0, 0, 0, 0, 0, 0x74};
  memcpy(code + 2, &flag, 4);
  return !memcmp((void*)at, code, sizeof code);
}

bool Switch(const Effect& e, bool on) {
  uintptr_t draw = Sym("PostEffects_DepthOfFieldTest"), count = Sym("PostEffects_Count");
  if (!draw || !count || !IsTest(draw + e.draw, 0xBB, e.flag) || (e.count && !IsTest(count + e.count, 0xBF, e.flag))) return false;
  static const uint8_t kAlways[] = {0x66, 0x90}, kNever[] = {0xEB};  // instead of je: go on, or jump
  const uint16_t code = on ? 0x9090 : 0;
  auto set = [&](uintptr_t at) {
    on ? WriteMem(at + 7, &code, 2) : WriteMem(at + 7, "\xEB", 1);
  };  // instead of je: always go on, or always jump
  set(draw + e.draw);
  if (e.count) set(count + e.count);
  return true;
}

void __fastcall NoOutline(void*, void*, void*) {}

bool OutlinesOff() {
  uintptr_t table = Sym("OutlineExtend_Vtbl");
  if (!table) return false;
  static const uint8_t kPass[] = {0x83, 0xEC, 0x10, 0x80, 0x79, 0x48, 0x00};  // sub esp, 0x10; cmp byte [ecx+0x48], 0
  if (memcmp(*(void**)(table + 0x40), kPass, sizeof kPass)) return false;
  void* none = (void*)&NoOutline;
  WriteMem(table + 0x40, &none, 4);
  return true;
}

}  // namespace

void InstallPostEffects() {
  for (const Effect& e : kEffects)
    if (!ConfigOn("Effects", e.key, true)) Log("post effects: %s %s", e.key, Switch(e, false) ? "off" : "NOT switched off");
  if (!ConfigOn("Effects", "Outlines", true)) Log("post effects: Outlines %s", OutlinesOff() ? "off" : "NOT switched off");
  if (ConfigOn("Effects", "AssassinFilter"))
    Log("post effects: AssassinFilter %s",
        AddShader(kAssassinFamily, kAssassinShader) && Switch(kAssassin, true) ? "on" : "NOT switched on");
}
