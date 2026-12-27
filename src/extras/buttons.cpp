// Icons of the controller's buttons (unsealed.ini [Controller] ButtonIcons = name of a folder in unsealed\buttons; empty = as in the game). Our own addition.
//
// The PC game writes the key of an action after its icon, for example "Tap (jump) [SPACE / (A)]"; the button is only there with a controller connected
// (0x879670). The button is one character, from a table with the 20 buttons and axes of the controller (0xD29F6C, read at 0x402C79): U+0100..0103, 0110,
// 0111, 2248, 2260, 2264, 2265. Two fonts have pictures of Xbox buttons there: "Eng PC 32" (texts) and "Eng Input 28". LB has the picture of LT and RB that
// of RT, in the game as well.
// So we draw the icons of the pack over these pictures when the two font textures are loaded. The pack has a PNG file per button, any size; what is missing
// stays as it is. Letters have their size in the font's table, apart from the texture, so with larger icons the whole texture is made 2 or 4 times
// as large. No game file is changed.
#include "extras/buttons.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>
namespace Gdiplus {  // its headers use min and max of windows.h
using std::max;
using std::min;
}  // namespace Gdiplus
#include <gdiplus.h>

namespace {

struct Pixel {
  uint8_t b, g, r, a;
};
struct Image {
  int w = 0, h = 0;
  std::vector<Pixel> px;
  Pixel& At(int x, int y) { return px[y * w + x]; }
  const Pixel& Clamped(int x, int y) const { return px[std::clamp(y, 0, h - 1) * w + std::clamp(x, 0, w - 1)]; }
};

constexpr int kTexW = 128, kTexH = 1024, kCell = 32, kIconH = 31, kButtons = 10;
constexpr uint32_t kDxt3 = 4;  // the engine's number of the format
const wchar_t* const kFiles[kButtons] = {L"a", L"b", L"x", L"y", L"lt", L"rt", L"ls", L"rs", L"start", L"back"};
const int kIconW[kButtons] = {31, 32, 32, 31, 32, 31, 31, 31, 31, 32};
struct Font {
  uint32_t texture;  // object id
  int v[kButtons];   // of the picture's top; the texture is upside down. All are at the left edge.
};
const Font kFonts[] = {{0x67edc007, {373, 53, 85, 341, 309, 789, 437, 405, 757, 277}},  // Eng PC 32
                       {0x74b84007, {178, 18, 50, 146, 114, 306, 242, 210, 274, 82}}};  // Eng Input 28

wchar_t g_dir[MAX_PATH + 64];

// ---- pictures

bool LoadPng(const wchar_t* path, Image& out) {
  Gdiplus::Bitmap bmp(path);
  if (bmp.GetLastStatus() != Gdiplus::Ok) return false;
  int w = bmp.GetWidth(), h = bmp.GetHeight();
  if (w < 1 || h < 1 || w > 2048 || h > 2048) return false;
  Gdiplus::Rect all(0, 0, w, h);
  Gdiplus::BitmapData d;
  if (bmp.LockBits(&all, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &d) != Gdiplus::Ok) return false;
  out.w = w, out.h = h;
  out.px.resize(w * h);
  for (int y = 0; y < h; y++) memcpy(&out.At(0, y), (uint8_t*)d.Scan0 + y * d.Stride, w * 4);
  bmp.UnlockBits(&d);
  return true;
}

// The part of the picture that is not empty: a border around the icon would make it small.
Image Trim(const Image& in) {
  int x0 = in.w, y0 = in.h, x1 = -1, y1 = -1;
  for (int y = 0; y < in.h; y++)
    for (int x = 0; x < in.w; x++)
      if (in.Clamped(x, y).a > 16) x0 = std::min(x0, x), x1 = std::max(x1, x), y0 = std::min(y0, y), y1 = std::max(y1, y);
  Image out;
  if (x1 < 0) return out;
  out.w = x1 - x0 + 1, out.h = y1 - y0 + 1;
  out.px.resize(out.w * out.h);
  for (int y = 0; y < out.h; y++) memcpy(&out.At(0, y), &in.Clamped(x0, y0 + y), out.w * 4);
  return out;
}

// Average of the picture around (x, y), `step` pixels wide; colours weighted by alpha, so that empty pixels do not darken the edge.
Pixel Sample(const Image& in, float x, float y, float step) {
  int n = std::max(1, (int)std::ceil(step));
  float sum[4] = {};
  for (int j = 0; j < n; j++)
    for (int i = 0; i < n; i++) {
      float fx = x + ((i + 0.5f) / n - 0.5f) * step - 0.5f, fy = y + ((j + 0.5f) / n - 0.5f) * step - 0.5f;
      int ix = (int)std::floor(fx), iy = (int)std::floor(fy);
      float ax = fx - ix, ay = fy - iy;
      for (int k = 0; k < 4; k++) {
        const Pixel& p = in.Clamped(ix + (k & 1), iy + (k >> 1));
        float a = p.a * (k & 1 ? ax : 1 - ax) * (k >> 1 ? ay : 1 - ay);
        sum[0] += p.b * a, sum[1] += p.g * a, sum[2] += p.r * a, sum[3] += a;
      }
    }
  if (sum[3] <= 0) return {};
  return {(uint8_t)(sum[0] / sum[3] + 0.5f), (uint8_t)(sum[1] / sum[3] + 0.5f), (uint8_t)(sum[2] / sum[3] + 0.5f),
          (uint8_t)(sum[3] / (n * n) + 0.5f)};
}

// ---- DXT3: blocks of 4 x 4 pixels: 16 * 4 bits alpha, two colours, 16 * 2 bits between them

Pixel From565(uint32_t c) {
  return {(uint8_t)((c & 31) * 255 / 31), (uint8_t)((c >> 5 & 63) * 255 / 63), (uint8_t)((c >> 11) * 255 / 31), 255};
}
uint16_t To565(const Pixel& p) { return (uint16_t)((p.r * 31 + 127) / 255 << 11 | (p.g * 63 + 127) / 255 << 5 | (p.b * 31 + 127) / 255); }

void Palette(uint16_t c0, uint16_t c1, Pixel (&pal)[4]) {
  Pixel a = pal[0] = From565(c0), b = pal[1] = From565(c1);
  auto mix = [](int x, int y) { return (uint8_t)((2 * x + y) / 3); };
  pal[2] = {mix(a.b, b.b), mix(a.g, b.g), mix(a.r, b.r), 255};
  pal[3] = {mix(b.b, a.b), mix(b.g, a.g), mix(b.r, a.r), 255};
}

void DecodeBlock(const uint8_t* s, Image& img, int bx, int by) {
  uint64_t alpha;
  uint16_t c[2];
  uint32_t bits;
  memcpy(&alpha, s, 8), memcpy(c, s + 8, 4), memcpy(&bits, s + 12, 4);
  Pixel pal[4];
  Palette(c[0], c[1], pal);
  for (int k = 0; k < 16; k++) {
    Pixel& p = img.At(bx * 4 + k % 4, by * 4 + k / 4);
    p = pal[bits >> (2 * k) & 3];
    p.a = (uint8_t)((alpha >> (4 * k) & 15) * 17);
  }
}

void EncodeBlock(const Image& img, int bx, int by, uint8_t* s) {
  Pixel px[16];
  uint64_t alpha = 0;
  int lo = 0, hi = 0, least = 1 << 30, most = -1;  // the darkest and the brightest pixel that can be seen
  for (int k = 0; k < 16; k++) {
    px[k] = img.Clamped(bx * 4 + k % 4, by * 4 + k / 4);
    alpha |= (uint64_t)((px[k].a * 15 + 127) / 255) << (4 * k);
    int light = px[k].r * 2 + px[k].g * 4 + px[k].b;
    if (px[k].a <= 8) continue;
    if (light < least) least = light, lo = k;
    if (light > most) most = light, hi = k;
  }
  uint16_t c[2] = {To565(px[hi]), To565(px[lo])};
  Pixel pal[4];
  Palette(c[0], c[1], pal);
  uint32_t bits = 0;
  for (int k = 0; k < 16 && c[0] != c[1]; k++) {
    int best = 0, bestError = 1 << 30;
    for (int i = 0; i < 4; i++) {
      int r = px[k].r - pal[i].r, g = px[k].g - pal[i].g, b = px[k].b - pal[i].b, error = r * r + g * g + b * b;
      if (error < bestError) bestError = error, best = i;
    }
    bits |= (uint32_t)best << (2 * k);
  }
  memcpy(s, &alpha, 8), memcpy(s + 8, c, 4), memcpy(s + 12, &bits, 4);
}

// ---- the font texture

// dxt: the texture. Draws the icons into it; -> how many times larger it is now (1, 2 or 4), 0 = nothing changed
int DrawIcons(const Font& font, const Image (&icons)[kButtons], std::vector<uint8_t>& dxt) {
  int largest = 0;
  for (const Image& i : icons) largest = std::max({largest, i.w, i.h});
  if (!largest) return 0;
  const int scale = largest <= kCell ? 1 : largest <= 2 * kCell ? 2 : 4;
  Image old, img;
  old.w = kTexW, old.h = kTexH;
  old.px.resize(kTexW * kTexH);
  for (int i = 0; i < kTexW * kTexH / 16; i++) DecodeBlock(&dxt[i * 16], old, i % (kTexW / 4), i / (kTexW / 4));
  if (scale == 1) {
    img = old;
  } else {
    img.w = kTexW * scale, img.h = kTexH * scale;
    img.px.resize(img.w * img.h);
    for (int y = 0; y < img.h; y++)
      for (int x = 0; x < img.w; x++) img.At(x, y) = Sample(old, (x + 0.5f) / scale, (y + 0.5f) / scale, 0);
  }
  std::vector<bool> changed(img.w / 4 * (img.h / 4), scale > 1);  // blocks; the others keep their bytes
  for (int b = 0; b < kButtons; b++) {
    const Image& icon = icons[b];
    if (!icon.w) continue;
    const int cell = kCell * scale, w = kIconW[b] * scale, h = kIconH * scale;
    const float step = std::max((float)icon.w / w, (float)icon.h / h);  // icon pixels per texel
    for (int y = 0; y < cell; y++)
      for (int x = 0; x < cell; x++) {
        float ix = icon.w / 2.f + (x + 0.5f - w / 2.f) * step, iy = icon.h / 2.f + (y + 0.5f - h / 2.f) * step;
        bool inside = ix >= 0 && iy >= 0 && ix < icon.w && iy < icon.h;
        int ty = img.h - 1 - (font.v[b] * scale + y);
        img.At(x, ty) = inside ? Sample(icon, ix, iy, step) : Pixel{};
        changed[ty / 4 * (img.w / 4) + x / 4] = true;
      }
  }
  dxt.resize(img.w * img.h);
  for (int i = 0; i < (int)changed.size(); i++)
    if (changed[i]) EncodeBlock(img, i % (img.w / 4), i / (img.w / 4), &dxt[i * 16]);
  return scale;
}

// ---- the game

struct CompiledTexture {
  void* vtable;
  uint8_t* data;
  uint32_t size, capacity;  // capacity: low 29 bits
  uint32_t r10, r14, r18, width, height, depth, mips, format;
};
struct TextureMap {
  void* vtable;
  uint32_t r04, width, height, depth, format, r18, r1c, mips, r24[10];
  CompiledTexture* compiled;
};
static_assert(offsetof(CompiledTexture, format) == 0x2C && offsetof(TextureMap, mips) == 0x20 && offsetof(TextureMap, compiled) == 0x4C);

typedef uint32_t(__thiscall* IdOfFn)(void* objects, void* obj, int, int);
typedef void(__thiscall* ReserveFn)(void* array, uint32_t count, int elementSize, void* heap, int);
typedef void(__cdecl* UploadFn)(TextureMap* map, void* out);  // hands the texture to the render thread, which gives it to Direct3D
UploadFn g_upload;

void Replace(TextureMap* map, const Font& font) {
  CompiledTexture* c = map->compiled;
  if (map->format != kDxt3 || map->mips != 1 || c->size != kTexW * kTexH) {
    Log("button icons: font texture %08x is not the one of the game, left as it is", font.texture);
    return;
  }
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
    Log("button icons: GDI+ does not start, icons NOT changed");
    return;
  }
  Image icons[kButtons];
  int found = 0;
  for (int b = 0; b < kButtons; b++) {
    wchar_t path[MAX_PATH + 80];
    swprintf_s(path, L"%s\\%s.png", g_dir, kFiles[b]);
    Image png;
    if (LoadPng(path, png)) icons[b] = Trim(png);
    else if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
      Log("button icons: %ls.png cannot be read or is larger than 2048 pixels", kFiles[b]);
    found += icons[b].w > 0;
  }
  Gdiplus::GdiplusShutdown(token);
  std::vector<uint8_t> dxt(c->data, c->data + c->size);
  int scale = DrawIcons(font, icons, dxt);
  if (!scale) {
    Log("button icons: NO icons in %ls", g_dir);
    return;
  }
  uint32_t size = (uint32_t)dxt.size();
  if (size > (c->capacity & 0x1fffffff)) ((ReserveFn)Sym("Array_Reserve"))(&c->data, size, 1, *(void**)Sym("g_ObjHeap"), 0);
  memcpy(c->data, dxt.data(), size);
  c->size = size;
  map->width = c->width = kTexW * scale;
  map->height = c->height = kTexH * scale;
  Log("button icons: %d of %d drawn into font texture %08x, now %u x %u", found, kButtons, font.texture, map->width, map->height);
}

void __cdecl UploadHook(TextureMap* map, void* out) {
  if (map->compiled && map->width == kTexW && map->height == kTexH) {
    uint32_t id = ((IdOfFn)Sym("ObjectManager_IdOf"))(*(void**)E.ObjMgrPtr, map, 1, 0);
    for (const Font& f : kFonts)
      if (f.texture == id) Replace(map, f);
  }
  g_upload(map, out);
}

}  // namespace

void InstallButtonIcons() {
  char name[64];
  ConfigText("Controller", "ButtonIcons", name, sizeof name);
  if (!*name) return;
  if (strpbrk(name, "\\/:*?\"<>|") || *name == '.') {
    Log("button icons: ButtonIcons=%s is not the name of a folder in unsealed\\buttons", name);
    return;
  }
  DWORD n = GetModuleFileNameW(nullptr, g_dir, MAX_PATH);
  wchar_t* slash = n && n < MAX_PATH ? wcsrchr(g_dir, L'\\') : nullptr;
  if (!slash) return;
  swprintf_s(slash + 1, g_dir + _countof(g_dir) - slash - 1, L"unsealed\\buttons\\%hs", name);
  DWORD attributes = GetFileAttributesW(g_dir);
  if (attributes == INVALID_FILE_ATTRIBUTES || !(attributes & FILE_ATTRIBUTE_DIRECTORY)) {
    Log("button icons: there is NO folder %ls", g_dir);
    return;
  }
  // push esi; push edi; mov ecx, lock
  static const uint8_t kProlog[] = {0x56, 0x57, 0xB9};
  uintptr_t f = Sym("Texture_Upload");
  uint8_t expect[7];
  if (f && Sym("ObjectManager_IdOf") && Sym("Array_Reserve") && Sym("g_ObjHeap") && !memcmp((void*)f, kProlog, sizeof kProlog)) {
    memcpy(expect, (void*)f, sizeof expect);  // the lock's address differs between the builds
    g_upload = (UploadFn)Detour(f, (void*)&UploadHook, sizeof expect, expect);
  }
  Log("button icons: %s%s", name, g_upload ? "" : ", hook FAILED, icons NOT changed");
}
