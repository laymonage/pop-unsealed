// Pictures of the controller's buttons. Our own additions.
//
// [Controller] ButtonIcons = name of a folder in unsealed\buttons; empty = as in the game.
// The PC game writes the key of an action after its icon, for example "Tap (jump) [SPACE / (A)]"; the button is only there with a controller connected
// (0x879670). The button is one character, from a table with the 20 buttons and axes of the controller (0xD29F6C, read at 0x402C79): U+0100..0103, 0110,
// 0111, 2248, 2260, 2264, 2265. Two fonts have pictures of Xbox buttons there: "Eng PC 32" (texts) and "Eng Input 28". LB has the picture of LT and RB that
// of RT, in the game as well.
// So we draw the icons of the pack over these pictures when the two font textures are loaded. The pack has a PNG file per button, any size; what is missing
// stays as it is. Letters have their size in the font's table, apart from the texture, so with larger icons the whole texture is made 2 or 4 times
// as large. No game file is changed.
//
// [Controller] ButtonPrompts = controller: buttons instead of the PC's icons for the actions (jump, sword ..), as on the Xbox 360.
// There the characters U+0116..011B, 011E, 011F, 0122, 0123, 012A, and 012B are buttons (font "Eng XBOX 32"), in "Eng PC 32" they are the actions; and the
// pages (prompts of the quick-time events, combo list) have the textures PC_button_a_Map and so on in the same places. Both get the pictures of the pack, or of
// the folder Xbox if there is none. Then "Tap (A) [SPACE / (A)]" says the same twice, so while a controller is connected the keys are left out of the texts.
//
// [Controller] ButtonPrompts = auto: these buttons while a controller was used last (lastdevice.cpp), the game's own icons and the keys after keyboard or mouse.
// * Pictures: each texture is handed to the render thread twice, as in the game and with the buttons. What draws it reads the number of the Direct3D texture
//   from a small object of the TextureMap (+0x58) every time, so the two numbers are exchanged to switch.
// * Texts: the game adds the keys once, when it writes a hint. The text without them is kept, and written again while the hint is on the screen.
#include "input/buttons.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "input/lastdevice.h"
#include <windows.h>
#include <objidl.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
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

constexpr int kTexW = 128, kTexH = 1024, kCell = 32, kIconH = 31;
constexpr uint32_t kDxt1 = 3, kDxt3 = 4;  // the engine's numbers of the formats
enum Button { kA, kB, kX, kY, kLt, kRt, kLs, kRs, kStart, kBack, kLb, kRb, kButtons };
const wchar_t* const kFiles[kButtons] = {L"a", L"b", L"x", L"y", L"lt", L"rt", L"ls", L"rs", L"start", L"back", L"lb", L"rb"};

// Pictures in the font textures. All are at the left edge; the texture is upside down.
struct Glyph {
  Button button;
  int v, w;  // top, width
};
const Glyph kInput28[] = {{kA, 178, 31},  {kB, 18, 32},   {kX, 50, 32},   {kY, 146, 31},     {kLt, 114, 32},
                          {kRt, 306, 31}, {kLs, 242, 31}, {kRs, 210, 31}, {kStart, 274, 31}, {kBack, 82, 32}};
const Glyph kPc32[] = {{kA, 373, 31},  {kB, 53, 32},   {kX, 85, 32},   {kY, 341, 31},     {kLt, 309, 32},
                       {kRt, 789, 31}, {kLs, 437, 31}, {kRs, 405, 31}, {kStart, 757, 31}, {kBack, 277, 32}};
const Glyph kPc32Actions[] = {{kA, 725, 31},  {kB, 245, 32},  {kX, 693, 31},  {kY, 213, 32},  {kLt, 149, 32},    {kRt, 629, 31},
                              {kLs, 661, 31}, {kRs, 181, 32}, {kLb, 565, 31}, {kRb, 597, 31}, {kStart, 533, 31}, {kBack, 501, 31}};
constexpr uint32_t kInput28Map = 0x74b84007, kPc32Map = 0x67edc007;  // object ids

// The picture of the whole controller, see controllerview.cpp
constexpr uint32_t kControllerMap = 0x9adfc020;
constexpr int kControllerW = 512, kControllerH = 256;

// The textures PC_*_Map: 64 x 64, the picture is a circle of 50 in the middle.
constexpr int kActionSize = 64, kActionCircle = 50;
struct Action {
  uint32_t texture;
  Button button;
};
const Action kActions[] = {{0x0c8bc016, kA},  {0x0c8bc025, kB},  {0x0c8bc034, kX},     {0x0c8bc043, kY},
                           {0x0c8bc070, kLt}, {0x0c8bc09d, kRt}, {0x0c8bc061, kLs},    {0x0c8bc08e, kRs},
                           {0x0c8bc052, kLb}, {0x0c8bc07f, kRb}, {0x0c8bc007, kStart}, {0x0c8bc0ac, kBack}};

typedef wchar_t Folder[MAX_PATH + 64];
Folder g_dir, g_actionDir;  // empty: these pictures stay as they are
bool g_follow;              // ButtonPrompts=auto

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

struct Placed {
  const Image* icon;
  int v, w;
};

// The icon as large as it fits into w x h, in the middle of it, seen at (x, y)
Pixel Fitted(const Image& icon, float x, float y, int w, int h) {
  const float step = std::max((float)icon.w / w, (float)icon.h / h);  // icon pixels per texel
  float ix = icon.w / 2.f + (x - w / 2.f) * step, iy = icon.h / 2.f + (y - h / 2.f) * step;
  return ix >= 0 && iy >= 0 && ix < icon.w && iy < icon.h ? Sample(icon, ix, iy, step) : Pixel{};
}

// dxt: the texture. Draws the icons into it; -> how many times larger it is now (1, 2 or 4)
int DrawIcons(const std::vector<Placed>& icons, std::vector<uint8_t>& dxt) {
  int largest = 0;
  for (const Placed& p : icons) largest = std::max({largest, p.icon->w, p.icon->h});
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
  for (const Placed& p : icons) {
    const int cell = kCell * scale;
    for (int y = 0; y < cell; y++)
      for (int x = 0; x < cell; x++) {
        int ty = img.h - 1 - (p.v * scale + y);
        img.At(x, ty) = Fitted(*p.icon, x + 0.5f, y + 0.5f, p.w * scale, kIconH * scale);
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
  uint32_t r50, flags;
  struct DrawnTexture* drawn;
  uint32_t uploaded, r60;
};
static_assert(offsetof(CompiledTexture, format) == 0x2C && offsetof(TextureMap, mips) == 0x20 && offsetof(TextureMap, compiled) == 0x4C);
static_assert(offsetof(TextureMap, drawn) == 0x58 && sizeof(TextureMap) == 0x64);
struct DrawnTexture {  // counted references; what is drawn with a TextureMap
  void* vtable;
  volatile long references;
  uint32_t number;  // of the Direct3D texture, 0 until the render thread has made it
};

typedef uint32_t(__thiscall* IdOfFn)(void* objects, void* obj, int, int);
typedef void(__thiscall* ReserveFn)(void* array, uint32_t count, int elementSize, void* heap, int);
typedef void(__cdecl* UploadFn)(TextureMap* map, void* out);  // hands the texture to the render thread, which gives it to Direct3D
UploadFn g_upload;

// The pictures of a folder, read once
struct Pack {
  Image icons[kButtons];
  int found = 0;
};
const Pack& LoadPack(const Folder& dir) {
  static Pack packs[2];
  static bool read[2];
  const int n = &dir == &g_actionDir;
  Pack& p = packs[n];
  if (read[n]) return p;
  read[n] = true;
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) {
    Log("button icons: GDI+ does not start, icons NOT changed");
    return p;
  }
  for (int b = 0; b < kButtons; b++) {
    wchar_t path[MAX_PATH + 80];
    swprintf_s(path, L"%s\\%s.png", dir, kFiles[b]);
    Image png;
    if (LoadPng(path, png)) p.icons[b] = Trim(png);
    else if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES)
      Log("button icons: %ls.png cannot be read or is larger than 2048 pixels", kFiles[b]);
    p.found += p.icons[b].w > 0;
  }
  Gdiplus::GdiplusShutdown(token);
  Log("button icons: %d of %d in %ls", p.found, kButtons, dir);
  return p;
}

void SetTexture(TextureMap* map, const std::vector<uint8_t>& dxt, int w, int h) {  // DXT3, one size only
  CompiledTexture* c = map->compiled;
  uint32_t size = (uint32_t)dxt.size();
  if (size > (c->capacity & 0x1fffffff)) ((ReserveFn)Sym("Array_Reserve"))(&c->data, size, 1, *(void**)Sym("g_ObjHeap"), 0);
  memcpy(c->data, dxt.data(), size);
  c->size = size;
  map->width = c->width = w, map->height = c->height = h;
  map->format = c->format = kDxt3, map->mips = c->mips = 1;
}

// ---- ButtonPrompts=auto: a second texture with the buttons

struct Second {
  TextureMap map;
  uint8_t compiled[0x50];  // a CompiledTexture with all its fields
  std::vector<uint8_t> dxt;
  DrawnTexture ours;
  DrawnTexture* games;  // null: replaced by a later one
  struct {
    DrawnTexture* drawn;
    uint32_t uploaded;
  } out;
  bool shown;
};
std::vector<std::unique_ptr<Second>> g_seconds;  // never freed: the render thread keeps the TextureMap
std::mutex g_secondsLock;

// To be called before the game's texture is handed over
void AddSecond(const TextureMap* map, std::vector<uint8_t> dxt, int w, int h) {
  if (!map->drawn) return;
  auto s = std::make_unique<Second>();
  s->dxt = std::move(dxt);
  s->map = *map;
  memcpy(s->compiled, map->compiled, sizeof s->compiled);
  auto* c = (CompiledTexture*)s->compiled;
  s->map.compiled = c;
  c->data = s->dxt.data(), c->size = c->capacity = (uint32_t)s->dxt.size();
  s->map.width = c->width = w, s->map.height = c->height = h;
  s->map.format = c->format = kDxt3, s->map.mips = c->mips = 1;
  s->ours = {nullptr, 1, 0};  // one reference stays, so the vtable is never used
  s->out = {&s->ours, 0};
  s->map.drawn = &s->ours;
  s->games = map->drawn;
  InterlockedIncrement(&s->games->references);  // stays valid when the game frees its texture; the number is 0 then
  g_upload(&s->map, &s->out);
  std::lock_guard lock(g_secondsLock);
  for (auto& old : g_seconds)
    if (old->games == s->games) old->games = nullptr;
  g_seconds.push_back(std::move(s));
}

void ShowSeconds(bool on) {
  std::lock_guard lock(g_secondsLock);
  for (auto& s : g_seconds)
    if (s->games && s->shown != on && s->games->number && s->ours.number) std::swap(s->games->number, s->ours.number), s->shown = on;
}

void ReplaceGlyphs(TextureMap* map, uint32_t id) {
  CompiledTexture* c = map->compiled;
  if (map->format != kDxt3 || map->mips != 1 || c->size != kTexW * kTexH) {
    Log("button icons: font texture %08x is not the one of the game, left as it is", id);
    return;
  }
  std::vector<Placed> icons, second;
  auto add = [](std::vector<Placed>& icons, const Folder& dir, auto& glyphs) {
    if (!*dir) return;
    const Pack& p = LoadPack(dir);
    for (const Glyph& g : glyphs)
      if (p.icons[g.button].w) icons.push_back({&p.icons[g.button], g.v, g.w});
  };
  if (id == kInput28Map) {
    add(icons, g_dir, kInput28);
  } else {
    add(icons, g_dir, kPc32);
    std::vector<Placed>& actions = g_follow ? second : icons;
    if (g_follow) second = icons;
    add(actions, g_actionDir, kPc32Actions);
  }
  std::vector<uint8_t> dxt(c->data, c->data + c->size);
  if (second.size() > icons.size()) {
    std::vector<uint8_t> copy = dxt;
    int scale = DrawIcons(second, copy);
    AddSecond(map, std::move(copy), kTexW * scale, kTexH * scale);
    Log("button icons: %d drawn into a second font texture %08x, %d x %d", (int)second.size(), id, kTexW * scale, kTexH * scale);
  }
  if (icons.empty()) return;
  int scale = DrawIcons(icons, dxt);
  SetTexture(map, dxt, kTexW * scale, kTexH * scale);
  Log("button icons: %d drawn into font texture %08x, now %u x %u", (int)icons.size(), id, map->width, map->height);
}

void ReplaceAction(TextureMap* map, const Action& action) {
  const Image& icon = LoadPack(g_actionDir).icons[action.button];
  if (!icon.w) return;
  const int largest = std::max(icon.w, icon.h), scale = largest <= kActionCircle ? 1 : largest <= 2 * kActionCircle ? 2 : 4;
  const int size = kActionSize * scale, circle = kActionCircle * scale, border = (size - circle) / 2;
  Image img;
  img.w = img.h = size;
  img.px.resize(size * size);
  for (int y = 0; y < size; y++)
    for (int x = 0; x < size; x++) img.At(x, size - 1 - y) = Fitted(icon, x - border + 0.5f, y - border + 0.5f, circle, circle);
  std::vector<uint8_t> dxt(size * size);
  for (int i = 0; i < size * size / 16; i++) EncodeBlock(img, i % (size / 4), i / (size / 4), &dxt[i * 16]);
  if (g_follow) AddSecond(map, std::move(dxt), size, size);
  else SetTexture(map, dxt, size, size);
  Log("button icons: action picture %08x is %ls %s, %d x %d", action.texture, kFiles[action.button], g_follow ? "with a controller" : "now",
      size, size);
}

struct Controller {
  ControllerPicture picture = ControllerPicture::kNone;
  const wchar_t* file = L"controller";
  Image png;
};
Controller LoadController() {
  Controller c;
  wchar_t path[MAX_PATH + 80], ps[MAX_PATH + 80];
  swprintf_s(path, L"%s\\controller.png", g_dir);
  swprintf_s(ps, L"%s\\controller_ps.png", g_dir);
  const bool xbox = GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES, playstation = GetFileAttributesW(ps) != INVALID_FILE_ATTRIBUTES;
  if (!xbox && !playstation) return c;
  if (xbox && playstation) Log("button icons: the folder has controller.png and controller_ps.png, controller.png is used");
  if (!xbox) c.file = L"controller_ps";
  Gdiplus::GdiplusStartupInput input;
  ULONG_PTR token;
  if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return c;
  if (LoadPng(xbox ? path : ps, c.png)) c.picture = xbox ? ControllerPicture::kXbox : ControllerPicture::kPlayStation;
  else Log("button icons: %ls.png cannot be read or is larger than 2048 pixels, the game's picture of the controller stays", c.file);
  Gdiplus::GdiplusShutdown(token);
  return c;
}
const Controller& PackPicture() {
  static const Controller c = LoadController();
  return c;
}

// controller.png or controller_ps.png of the pack. Not trimmed: the lines to the labels have to stay where they are.
void ReplaceController(TextureMap* map) {
  if (PackController() == ControllerPicture::kNone) return;
  const Image& png = PackPicture().png;
  Image img;
  const int scale = png.w <= kControllerW && png.h <= kControllerH ? 1 : png.w <= 2 * kControllerW && png.h <= 2 * kControllerH ? 2 : 4;
  img.w = kControllerW * scale, img.h = kControllerH * scale;
  img.px.resize(img.w * img.h);
  for (int y = 0; y < img.h; y++)
    for (int x = 0; x < img.w; x++) img.At(x, img.h - 1 - y) = Fitted(png, x + 0.5f, y + 0.5f, img.w, img.h);
  std::vector<uint8_t> dxt(img.w * img.h);
  for (int i = 0; i < img.w * img.h / 16; i++) EncodeBlock(img, i % (img.w / 4), i / (img.w / 4), &dxt[i * 16]);
  SetTexture(map, dxt, img.w, img.h);
  Log("button icons: %ls.png is the picture of the controller now, %d x %d", PackPicture().file, img.w, img.h);
}

void __cdecl UploadHook(TextureMap* map, void* out) {
  bool font = map->width == kTexW && map->height == kTexH;
  bool action = *g_actionDir && map->width == kActionSize && map->height == kActionSize && map->format == kDxt1;
  bool controller = *g_dir && map->width == kControllerW && map->height == kControllerH && ConfigOn("Controller", "ControllerView");
  if (map->compiled && (font || action || controller)) {
    uint32_t id = ((IdOfFn)Sym("ObjectManager_IdOf"))(*(void**)E.ObjMgrPtr, map, 1, 0);
    if (font && (id == kPc32Map || id == kInput28Map)) ReplaceGlyphs(map, id);
    if (controller && id == kControllerMap) ReplaceController(map);
    for (const Action& a : kActions)
      if (action && a.texture == id) ReplaceAction(map, a);
  }
  g_upload(map, out);
}

// Whether the texts are for a controller
typedef uint8_t(__thiscall* HasControllerFn)(void* manager);
uint8_t __fastcall ForController(void* manager, void*) {
  return ((HasControllerFn)Sym("Input_HasController"))(manager) && (!g_follow || ControllerUsedLast());
}

// Writes the keys behind the icons of a text, "[SPACE / (A)]". It gives back the text itself if the game has no input devices.
typedef const wchar_t*(__thiscall* AddKeysFn)(void* settings, const wchar_t* text);
AddKeysFn g_addKeys;
const wchar_t* AddKeys(void* settings, const wchar_t* text) {
  static const struct {
    wchar_t icon;
    Button button;
  } kIcons[] = {{0x116, kBack}, {0x117, kStart}, {0x118, kLb}, {0x119, kRb}, {0x11a, kLt}, {0x11b, kRt},
                {0x11e, kLs},   {0x11f, kRs},    {0x122, kY},  {0x123, kX},  {0x12a, kB},  {0x12b, kA}};
  auto* manager = *(void**)Sym("g_InputDevicesPtr");
  if (!manager || !ForController(manager, nullptr)) return g_addKeys(settings, text);
  const Pack& p = LoadPack(g_actionDir);
  for (const wchar_t* c = text; *c; c++)
    for (auto& i : kIcons)
      if (*c == i.icon && !p.icons[i.button].w)
        return g_addKeys(settings, text);  // still the icon of the action: its button has to be named
  return text;
}

// ButtonPrompts=auto: the texts as they were before the keys were added, by the text element that they were written to
struct Written {
  void* element;
  void* settings;
  std::wstring text;
};
Written g_written[4], g_next;  // g_next: keys added, not written yet
const wchar_t* g_nextResult;   // the text with the keys
int g_writtenAt;
bool g_writtenForController;

const wchar_t* __fastcall AddKeysHook(void* settings, void*, const wchar_t* text) {
  if (!g_follow) return AddKeys(settings, text);
  g_next = {nullptr, settings, text};
  return g_nextResult = AddKeys(settings, text);
}

typedef void(__thiscall* SetTextFn)(void* element, const wchar_t* text);
SetTextFn g_setText;
void __fastcall SetTextHook(void* element, void*, const wchar_t* text) {
  for (Written& w : g_written)
    if (w.element == element) w.element = nullptr;
  if (g_nextResult && text == g_nextResult) {
    g_next.element = element;
    std::swap(g_written[g_writtenAt++ % _countof(g_written)], g_next);
    g_nextResult = nullptr;
  }
  g_setText(element, text);
}

struct Hint {  // the hint on the screen
  uint8_t pad[0x54];
  void* info;  // null: none
  uint8_t pad2[0x84 - 0x58];
  void* elements[2];
};
static_assert(offsetof(Hint, info) == 0x54 && offsetof(Hint, elements) == 0x84);
typedef void(__thiscall* HintUpdateFn)(Hint* hint, int, int);
HintUpdateFn g_hintUpdate;
void __fastcall HintUpdateHook(Hint* hint, void*, int a, int b) {
  const bool controller = ControllerUsedLast();
  if (controller != g_writtenForController) {
    g_writtenForController = controller;
    for (void* element : hint->elements)
      for (Written& w : g_written)
        if (hint->info && element && w.element == element) {
          g_setText(element, AddKeys(w.settings, w.text.c_str()));
          static int logged;  // the first ones are enough to see that it works
          if (logged++ < 4) Log("button icons: hint written again for the %s", controller ? "controller" : "keyboard");
        }
  }
  g_hintUpdate(hint, a, b);
}

void InstallFollow() {
  // The game asks in 0x879670 whether there is a controller: then it adds its buttons
  uintptr_t keys = Sym("Text_AddKeys"), ask = 0;
  for (uintptr_t a = keys; keys && a < keys + 0x80 && !ask; a++)
    if (*(uint8_t*)a == 0xE8 && a + 5 + *(int32_t*)(a + 1) == Sym("Input_HasController")) ask = a;
  static const uint8_t kSetText[] = {0x8B, 0x54, 0x24, 0x04, 0x56};             // mov edx, [esp+4]; push esi
  static const uint8_t kUpdate[] = {0x83, 0xEC, 0x38, 0x53, 0x55, 0x56, 0x57};  // sub esp, 38h; push ebx; push ebp; push esi; push edi
  if (ask) RedirectCall(ask, (void*)&ForController);
  if (Sym("TextElement_Set")) g_setText = (SetTextFn)Detour(Sym("TextElement_Set"), (void*)&SetTextHook, sizeof kSetText, kSetText);
  if (g_setText && Sym("Hint_Update"))
    g_hintUpdate = (HintUpdateFn)Detour(Sym("Hint_Update"), (void*)&HintUpdateHook, sizeof kUpdate, kUpdate);
  Log("button icons: the prompts follow the device used last%s%s", ask ? "" : ", keys in the texts FAILED",
      g_hintUpdate ? "" : ", a hint on the screen does NOT change");
}

// -> whether there is such a folder in unsealed\buttons
bool FindPack(const char* name, Folder& dir) {
  if (strpbrk(name, "\\/:*?\"<>|") || *name == '.') {
    Log("button icons: ButtonIcons=%s is not the name of a folder in unsealed\\buttons", name);
    return false;
  }
  DWORD n = GetModuleFileNameW(nullptr, dir, MAX_PATH);
  wchar_t* slash = n && n < MAX_PATH ? wcsrchr(dir, L'\\') : nullptr;
  if (slash) swprintf_s(slash + 1, dir + _countof(dir) - slash - 1, L"unsealed\\buttons\\%hs", name);
  DWORD attributes = slash ? GetFileAttributesW(dir) : INVALID_FILE_ATTRIBUTES;
  if (attributes != INVALID_FILE_ATTRIBUTES && attributes & FILE_ATTRIBUTE_DIRECTORY) return true;
  Log("button icons: there is NO folder %ls", dir);
  *dir = 0;
  return false;
}

}  // namespace

void UpdateButtonPrompts() {
  if (g_follow) ShowSeconds(ControllerUsedLast());
}

ControllerPicture PackController() { return *g_dir && g_upload ? PackPicture().picture : ControllerPicture::kNone; }

void InstallButtonIcons() {
  char name[64];
  ConfigText("Controller", "ButtonIcons", name, sizeof name);
  char prompts[16];
  ConfigText("Controller", "ButtonPrompts", prompts, sizeof prompts);
  g_follow = !_stricmp(prompts, "auto");
  const bool actions = g_follow || !_stricmp(prompts, "controller");
  if (!actions && *prompts && _stricmp(prompts, "original")) Log("button icons: unknown ButtonPrompts \"%s\", original", prompts);
  if (*name) FindPack(name, g_dir);
  if (actions) FindPack(*g_dir ? name : "Xbox", g_actionDir);
  if (!*g_dir && !*g_actionDir) return;
  // push esi; push edi; mov ecx, lock
  static const uint8_t kProlog[] = {0x56, 0x57, 0xB9};
  uintptr_t f = Sym("Texture_Upload");
  uint8_t expect[7];
  if (f && Sym("ObjectManager_IdOf") && Sym("Array_Reserve") && Sym("g_ObjHeap") && !memcmp((void*)f, kProlog, sizeof kProlog)) {
    memcpy(expect, (void*)f, sizeof expect);  // the lock's address differs between the builds
    g_upload = (UploadFn)Detour(f, (void*)&UploadHook, sizeof expect, expect);
  }
  if (g_upload && *g_actionDir) {
    // push ebp; mov ebp, esp; and esp, -8
    static const uint8_t kAddKeys[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF8};
    uintptr_t keys = Sym("Text_AddKeys");
    if (keys && Sym("g_InputDevicesPtr") && Sym("Input_HasController"))
      g_addKeys = (AddKeysFn)Detour(keys, (void*)&AddKeysHook, sizeof kAddKeys, kAddKeys);
    if (!g_addKeys) Log("button icons: hook of the texts FAILED, the keys stay in them");
    if (g_follow) InstallFollow();
  }
  Log("button icons: %s%s%s", *g_dir ? name : "the game's", *g_actionDir ? ", also for the actions" : "",
      g_upload ? "" : ", hook FAILED, icons NOT changed");
}
