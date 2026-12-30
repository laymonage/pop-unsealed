// Sharper shadows (unsealed.ini [Display] ShadowResolution = 2048 or 4096; 1024, 0 or empty = as in the game). Our own addition.
//
// The sun's shadows are drawn into four square maps around the Prince, each for a larger area with fewer details (0x4A4250; radius 4, 16 and 64 m and
// the shadow distance, unless the data says otherwise). They lie side by side in one texture of 4096 x 1024. The size is a number in the code, in all of
// these places:
// * 0xAF14F0 draws one of the maps: size of the texture, and of the part that belongs to the map
// * 0x4901B0 moves a map in steps of whole pixels, so that the edges do not flicker while the Prince walks
// * 0x4984E0 and 0x498AD0 find the part of a map that the camera can see
// * 0x4A4250: the bias against surfaces that shadow themselves, the diagonal of a pixel
// * the pixel shaders, which smooth the edge between four pixels: 4096, 1024 and one divided by each are constants in all 2588 of the game and 1969 of
//   the Epilogue that read the maps, and in no other. They are replaced when the game hands a shader to Direct3D (0x4E4A00).
//
// Render targets come from a pool (0x4AA3B0). It gives out any free depth buffer that is large enough, or replaces it with a larger one, and the colour
// target then has to be as large as that. The maps are now larger than the screen, so their targets and all others are kept apart.
#include "graphics/shadows.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

constexpr uint32_t kOwnSize = 1024;
uint32_t g_size;        // wanted; what the graphics card allows once g_on is known
bool g_on;              // the code is changed
float g_sizeF, g_half;  // for the changed instructions
float g_bias;

// ---- the numbers in the code
struct Load {  // an SSE instruction that reads a constant
  const char* function;
  int at;
  uint8_t op[4];
  float own;
  const float* ours;
};
const Load kLoads[] = {
    {"Shadow_FitCascade", 0xE6, {0xF3, 0x0F, 0x10, 0x05}, 0.5f + 0.5f / kOwnSize, &g_half},  // middle of the map, half a pixel further
    {"Shadow_FitCascade", 0x27F, {0xF3, 0x0F, 0x10, 0x05}, kOwnSize, &g_sizeF},
    {"Shadow_ViewCorners", 0x183, {0xF3, 0x0F, 0x10, 0x1D}, kOwnSize, &g_sizeF},
    {"Shadow_Scissor", 0x78, {0xF3, 0x0F, 0x10, 0x05}, kOwnSize, &g_sizeF},
    {"Shadow_Setup", 0x4E0, {0xF3, 0x0F, 0x59, 0x0D}, 0, &g_bias},
};
constexpr int kPushes[] = {0x14B, 0x184, 0x189};   // push 1024 in Shadow_DrawCascade
constexpr int kPushWidth = 0x150, kShift = 0x16D;  // push 4096; shl ebx, 10

bool IsPush(uintptr_t at, uint32_t value) { return *(uint8_t*)at == 0x68 && *(uint32_t*)(at + 1) == value; }

bool CodeAsExpected() {
  for (auto& l : kLoads) {
    uintptr_t f = Sym(l.function);
    if (!f || memcmp((void*)(f + l.at), l.op, 4)) return false;
    float value = **(const float**)(f + l.at + 4);
    if (l.own ? value != l.own : value < 1.40f / kOwnSize || value > 1.42f / kOwnSize) return false;
  }
  uintptr_t draw = Sym("Shadow_DrawCascade");
  static const uint8_t kShl[] = {0xC1, 0xE3, 0x0A};
  if (!draw || !IsPush(draw + kPushWidth, 4 * kOwnSize) || memcmp((void*)(draw + kShift), kShl, sizeof kShl)) return false;
  for (int at : kPushes)
    if (!IsPush(draw + at, kOwnSize)) return false;
  return true;
}

void ChangeCode() {
  g_sizeF = (float)g_size;
  g_half = 0.5f + 0.5f / g_size;
  g_bias = **(const float**)(Sym("Shadow_Setup") + 0x4E0 + 4) * kOwnSize / g_size;
  for (auto& l : kLoads) WriteMem(Sym(l.function) + l.at + 4, &l.ours, 4);
  uintptr_t draw = Sym("Shadow_DrawCascade");
  uint32_t width = 4 * g_size;
  uint8_t shift = 10;
  while (kOwnSize << (shift - 10) < g_size) shift++;
  WriteMem(draw + kPushWidth + 1, &width, 4);
  WriteMem(draw + kShift + 2, &shift, 1);
  for (int at : kPushes) WriteMem(draw + at + 1, &g_size, 4);
}

// ---- the pool of render targets
struct Target {
  uint32_t r0, format, state;  // state: 0 free, 1 in use, 3 empty slot
  uint8_t pad[0x30];
  uint32_t width, height;
  uint8_t rest[0xAC - 0x44];
};
static_assert(sizeof(Target) == 0xAC);
constexpr uint32_t kMaxTargets = 64;

typedef void*(__thiscall* GetTargetFn)(uint8_t* renderer, void* desc, uint32_t w, uint32_t h, int depth, int depthIndex, int format, int f2,
                                       int f3, int f4);
GetTargetFn g_getTarget;
void* __fastcall GetTargetHook(uint8_t* renderer, void*, void* desc, uint32_t w, uint32_t h, int depth, int depthIndex, int format, int f2,
                               int f3, int f4) {
  if (!g_on) return g_getTarget(renderer, desc, w, h, depth, depthIndex, format, f2, f3, f4);
  auto* targets = (Target*)(renderer + 0x2D8);
  uint32_t count = *(uint32_t*)(renderer + 0x2DD8);
  auto isMap = [](uint32_t width, uint32_t height) { return width == 4 * g_size && height == g_size; };
  uint64_t hidden = 0;
  for (uint32_t i = 0; i < count && i < kMaxTargets; i++)
    if (targets[i].state == 0 && isMap(targets[i].width, targets[i].height) != isMap(w, h)) targets[i].state = 1, hidden |= 1ull << i;
  void* result = g_getTarget(renderer, desc, w, h, depth, depthIndex, format, f2, f3, f4);
  for (uint32_t i = 0; i < kMaxTargets; i++)
    if (hidden >> i & 1) targets[i].state = 0;
  return result;
}

// ---- the pixel shaders
// Shader with the numbers of the larger maps; empty if it does not read them. Layout: Direct3D 9 shader code, "def" = opcode 0x51.
std::vector<uint32_t> ChangeShader(const uint32_t* code) {
  static const float kOwn[4] = {4 * kOwnSize, kOwnSize, 1.0f / (4 * kOwnSize), 1.0f / kOwnSize};
  const float ours[4] = {4.0f * g_size, (float)g_size, 1.0f / (4 * g_size), 1.0f / g_size};
  std::vector<std::pair<size_t, int>> found;
  unsigned kinds = 0;
  size_t i = 1;
  while (code[i] != 0xFFFF) {
    uint32_t op = code[i] & 0xFFFF;
    if (op == 0x51)
      for (size_t k = i + 2; k < i + 6; k++)
        for (int n = 0; n < 4; n++)
          if (!memcmp(&code[k], &kOwn[n], 4)) found.push_back({k, n}), kinds |= 1u << n;
    i += op == 0xFFFE ? 1 + (code[i] >> 16 & 0x7FFF) : 1 + (code[i] >> 24 & 0xF);
  }
  if (kinds != 0xF) return {};
  std::vector<uint32_t> out(code, code + i + 1);
  for (auto& f : found) memcpy(&out[f.first], &ours[f.second], 4);
  return out;
}

void Start(IDirect3DDevice9* device) {
  D3DCAPS9 caps = {};
  if (FAILED(device->GetDeviceCaps(&caps))) caps.MaxTextureWidth = 0;
  uint32_t wanted = g_size;
  while (g_size > kOwnSize && 4 * g_size > caps.MaxTextureWidth) g_size /= 2;
  if (g_size > kOwnSize) ChangeCode(), g_on = true;
  Log("shadows: ShadowResolution %u, the graphics card allows textures of %u, set to %u", wanted, (unsigned)caps.MaxTextureWidth, g_size);
}

typedef void*(__thiscall* CreateShaderFn)(IDirect3DDevice9** renderer, void* out, const uint32_t* code, const void* key);
CreateShaderFn g_createShader;
void* __fastcall CreateShaderHook(IDirect3DDevice9** renderer, void*, void* out, const uint32_t* code, const void* key) {
  static const bool started = (Start(*renderer), true);  // before the first shader: here is the device, and nothing has been drawn
  (void)started;
  if (g_on) {
    auto changed = ChangeShader(code);
    if (!changed.empty()) return g_createShader(renderer, out, changed.data(), key);
  }
  return g_createShader(renderer, out, code, key);
}

}  // namespace

void InstallShadows() {
  char text[16];
  ConfigText("Display", "ShadowResolution", text, sizeof text);
  if (!*text || !strcmp(text, "0") || !strcmp(text, "1024")) return;
  g_size = !strcmp(text, "2048") ? 2048 : !strcmp(text, "4096") ? 4096 : 0;
  if (!g_size) {
    Log("shadows: ShadowResolution=%s is not 1024, 2048 or 4096, left as in the game", text);
    return;
  }
  uintptr_t get = Sym("Renderer_GetTarget"), create = Sym("PixelShader_Create");
  static const uint8_t kGetProlog[] = {0x83, 0xEC, 0x44, 0x53, 0x55}, kCreateProlog[] = {0x81, 0xEC, 0x80, 0, 0, 0};
  bool ok = CodeAsExpected() && get && create && !memcmp((void*)create, kCreateProlog, sizeof kCreateProlog);
  if (ok) g_getTarget = (GetTargetFn)Detour(get, (void*)&GetTargetHook, sizeof kGetProlog, kGetProlog);
  if (g_getTarget) g_createShader = (CreateShaderFn)Detour(create, (void*)&CreateShaderHook, sizeof kCreateProlog, kCreateProlog);
  if (!g_createShader) Log("shadows: NOT changed");
}
