// Menu pages, HUD and subtitles keep their shape (unsealed.ini [Display] KeepUIShape). The game lays them out on a page of 1280 x 720 (or a 4:3 one,
// for ratios up to 1.5) and stretches it to the window: 1.3 times too wide at 21:9, 10 % too narrow at 16:10. All of it is drawn as quads by one
// function (Steam 0xAC0EE0), which scales every corner once, to the window. Here the page goes into the middle of the window at its own ratio. What
// spans the page is a background (pause menu, map, loading screen, the shade behind a hint) and still reaches the window's edges: only its outermost part
// is stretched, more and more towards the edge, because the map's regions and the pause menu's panel are painted into it and belong under the markers and
// texts. The mouse is converted between window and page by two other functions. When the page has the picture's ratio, nothing changes.
#include "graphics/pageshape.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

struct Vertex {
  float x, y, z, u, v;
};
static_assert(sizeof(Vertex) == 0x14);

const float* g_aspect;     // the picture's ratio, whole percent / 100 (Steam 0xF2F144)
uint8_t* const* g_canvas;  // +0x84, +0x86: size of the page (Steam 0xF456FC)

// Part of the window that the page takes, for each direction; one of them is 1.
struct Fit {
  float x, y;
};
Fit FitPage(float pageW, float pageH, float viewW, float viewH) {
  if (pageW < 1 || pageH < 1 || viewW < 1 || viewH < 1) return {1, 1};
  float page = pageW / pageH, picture = *g_aspect;
  // The setting is cut to whole percent. A stretched window has another ratio than the picture: then the setting counts.
  if (std::fabs(viewW / viewH - picture) < 0.011f) picture = viewW / viewH;
  if (picture < 0.5f || std::fabs(page - picture) < 0.011f) return {1, 1};
  return page < picture ? Fit{page / picture, 1} : Fit{1, picture / page};
}

float Inside(float v, float size, float fit) { return fit == 1 ? v : size / 2 + (v - size / 2) * fit; }

constexpr float kEdge = 8;                       // some backgrounds lie a little off the page, one at 1 to 1281
constexpr float kMarginX = 80, kMarginY = 40;    // the part of a background that is stretched, at each side of a page of 1280 x 720
constexpr int kStrips = 8, kCuts = 2 * kStrips;  // the stretched part is drawn in strips

struct Range {
  float lo, hi;
};
Range Extent(const Vertex* q, float Vertex::* axis) {
  Range r = {q[0].*axis, q[0].*axis};
  for (int i = 1; i < 4; ++i) r.lo = fminf(r.lo, q[i].*axis), r.hi = fmaxf(r.hi, q[i].*axis);
  return r;
}

// Where a background's point goes, in coordinates of the stretched page: like the page itself in the middle; from the margin on at first with the
// same scale, then wider and wider up to the window's edge.
float Stretch(float v, float size, float fit, float margin) {
  if (v > size / 2) return size - Stretch(size - v, size, fit, margin);
  if (v >= margin) return Inside(v, size, fit);
  float start = Inside(margin, size, fit), even = fit * margin, t = (margin - v) / margin;
  return start - even * t - (start - even) * t * t;
}

Vertex Between(const Vertex& a, const Vertex& b, float t) {
  return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.u + (b.u - a.u) * t, a.v + (b.v - a.v) * t};
}

// Corners go round the quad: 0-1 and 3-2 are the sides along `axis`. A side on the page's edge goes to the window's edge.
void AddBackground(std::vector<Vertex>& out, const Vertex* q, float Vertex::* axis, float size, float fit, float margin) {
  float from = q[0].*axis, length = q[1].*axis - from;
  float done = 0;
  Vertex last[2] = {};
  for (int i = 0; i <= kCuts + 1; ++i) {
    // place on the page: the strips' borders of the near margin, then those of the far one
    float at = i <= kStrips ? margin * i / kStrips : size - margin * (kCuts + 1 - i) / kStrips;
    if (length < 0) at = size - at;
    bool first = i == 0, end = i == kCuts + 1;
    float t = first ? 0.0f : end ? 1.0f : fminf(fmaxf((at - from) / length, 0.0f), 1.0f);
    if (!first && t <= done) continue;  // the quad does not reach that far
    Vertex cut[2] = {Between(q[0], q[1], t), Between(q[3], q[2], t)};
    at = from + length * t;
    float place = Stretch(at, size, fit, margin);
    if (t == 0 || t == 1) place = at <= kEdge ? 0 : at >= size - kEdge ? size : place;
    cut[0].*axis = cut[1].*axis = place;
    if (!first) out.insert(out.end(), {last[0], cut[0], cut[1], last[1]});
    last[0] = cut[0], last[1] = cut[1], done = t;
  }
}

// As wide as the page, or as high as it and beginning at its left or right edge (and the same with the directions swapped): the hint's shade, the two
// painted layers of the map, one of which ends at 1024 of 1280.
bool IsBackground(const Vertex* q, float Vertex::* axis, float Vertex::* other, float size, float otherSize) {
  Range a = Extent(q, axis), b = Extent(q, other);
  bool begins = a.lo <= kEdge, ends = a.hi >= size - kEdge;
  return (begins && ends) || ((begins || ends) && b.lo <= kEdge && b.hi >= otherSize - kEdge);
}

bool Close(float a, float b) { return std::fabs(a - b) < 0.5f; }

std::vector<Vertex> g_corners;  // only the render thread draws
Vertex* g_end;

// Returns the first corner to draw, g_end is the end.
Vertex* __cdecl PlaceBatch(uint8_t* batch, Vertex* first, Vertex* end, float scaleX, float scaleY) {
  g_end = end;
  float w = *(uint16_t*)(batch + 0xB58), h = *(uint16_t*)(batch + 0xB5A);
  Fit fit = FitPage(w, h, scaleX * w, scaleY * h);
  bool wide = fit.x != 1, tall = fit.y != 1, background = false;
  float Vertex::* axis = wide ? &Vertex::x : &Vertex::y;
  float Vertex::* other = wide ? &Vertex::y : &Vertex::x;
  float size = wide ? w : h, otherSize = wide ? h : w, part = wide ? fit.x : fit.y;
  if (wide || tall)
    for (Vertex* q = first; q + 4 <= end && !background; q += 4) background = IsBackground(q, axis, other, size, otherSize);
  if (background) {  // needs more corners than the batch has: drawn from a copy, the batch stays as it was
    g_corners.clear();
    for (Vertex* q = first; q + 4 <= end; q += 4) {
      bool upright = Close(q[0].y, q[1].y) && Close(q[1].x, q[2].x) && Close(q[2].y, q[3].y) && Close(q[3].x, q[0].x);
      bool turned = Close(q[0].x, q[1].x) && Close(q[1].y, q[2].y) && Close(q[2].x, q[3].x) && Close(q[3].y, q[0].y);
      if (IsBackground(q, axis, other, size, otherSize) && (upright || turned)) {
        const Vertex round[4] = {q[1], q[2], q[3], q[0]};
        AddBackground(g_corners, upright == wide ? q : round, axis, size, part, (wide ? kMarginX / 1280 : kMarginY / 720) * size);
      } else {
        g_corners.insert(g_corners.end(), q, q + 4);
        for (int i = 1; i <= 4; ++i) {
          Vertex& v = *(g_corners.end() - i);
          v.*axis = Inside(v.*axis, size, part);
        }
      }
    }
    for (Vertex& v : g_corners) v.x *= scaleX, v.y *= scaleY;
    g_end = g_corners.data() + g_corners.size();
    return g_corners.data();
  }
  for (Vertex* v = first; v != end; ++v) v->x = Inside(v->x, w, fit.x) * scaleX, v->y = Inside(v->y, h, fit.y) * scaleY;
  if (first != end) *(uint32_t*)(batch + 0xB5C) |= 0x200;  // scaled, as the game's own loop does
  return first;
}

// Mouse: +0xA8, +0xAC = position on the page, +0xB0, +0xB4 = size of the window's inside.
typedef void(__thiscall* MouseMovedFn)(uint8_t* mgr, HWND wnd, int x, int y, int w, int h);
typedef void(__thiscall* MovePointerFn)(uint8_t* mgr, int x, int y);
MouseMovedFn g_mouseMoved;
MovePointerFn g_movePointer;

void PageSize(float& w, float& h) {
  uint8_t* canvas = *g_canvas;
  w = canvas ? *(int16_t*)(canvas + 0x84) : 0.0f, h = canvas ? *(int16_t*)(canvas + 0x86) : 0.0f;
}

void __fastcall MouseMovedHook(uint8_t* mgr, void*, HWND wnd, int x, int y, int w, int h) {
  g_mouseMoved(mgr, wnd, x, y, w, h);
  if (w < 16 || h < 16) return;  // the game ignores these
  float pw, ph;
  PageSize(pw, ph);
  Fit fit = FitPage(pw, ph, (float)w, (float)h);
  if (fit.x != 1) *(int*)(mgr + 0xA8) = (int)lroundf(Inside(*(int*)(mgr + 0xA8) + 0.0f, pw, 1 / fit.x));
  if (fit.y != 1) *(int*)(mgr + 0xAC) = (int)lroundf(Inside(*(int*)(mgr + 0xAC) + 0.0f, ph, 1 / fit.y));
}

void __fastcall MovePointerHook(uint8_t* mgr, void*, int x, int y) {
  float pw, ph;
  PageSize(pw, ph);
  Fit fit = FitPage(pw, ph, (float)*(int*)(mgr + 0xB0), (float)*(int*)(mgr + 0xB4));
  if (fit.x == 1 && fit.y == 1) return g_movePointer(mgr, x, y);
  int wx = (int)lroundf(Inside((float)x, pw, fit.x)), wy = (int)lroundf(Inside((float)y, ph, fit.y));
  g_movePointer(mgr, wx, wy);
  if (*(int*)(mgr + 0xA8) == wx) *(int*)(mgr + 0xA8) = x;  // it keeps what it was given as the position on the page
  if (*(int*)(mgr + 0xAC) == wy) *(int*)(mgr + 0xAC) = y;
}

// Replaces the game's scaling loop, goes on where it draws (that skips a reload of ebp and an empty destructor):
// edi = batch, ebp / ebx = first corner / end, xmm0 / xmm1 = window / page.
bool PatchScaling() {
  uintptr_t at[2];
  // cvtsi2ss xmm2, ecx; divss xmm1, xmm2; je <done>; jmp <loop>; lea ecx, [ecx]; loop: movaps xmm2, xmm0; mulss xmm2, [ebp]
  if (ScanAll(ExeSection(".text"), "F3 0F 2A D1 F3 0F 5E CA 74 31 EB 03 8D 49 00 0F 28 D0 F3 0F 59 55 00", at, 2) != 1) return false;
  uintptr_t site = at[0] + 8, draw = site + 2 + 0x31 + 12;
  static const uint8_t kStub[] = {0x83, 0xEC, 0x08,                    // sub esp, 8
                                  0xF3, 0x0F, 0x11, 0x4C, 0x24, 0x04,  // movss [esp+4], xmm1
                                  0xF3, 0x0F, 0x11, 0x04, 0x24,        // movss [esp], xmm0
                                  0x53, 0x55, 0x57,                    // push ebx; push ebp; push edi
                                  0xE8, 0,    0,    0,    0,           // call PlaceBatch
                                  0x83, 0xC4, 0x14,                    // add esp, 20
                                  0x8B, 0xE8,                          // mov ebp, eax
                                  0x8B, 0x1D, 0,    0,    0,    0,     // mov ebx, [g_end]
                                  0x89, 0x5C, 0x24, 0x18,              // mov [esp+18], ebx
                                  0xE9, 0,    0,    0,    0};          // jmp <draw>
  auto* stub = (uint8_t*)VirtualAlloc(nullptr, sizeof kStub, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  if (!stub) return false;
  memcpy(stub, kStub, sizeof kStub);
  auto rel = [](uint8_t* operand, uintptr_t target) { *(int32_t*)operand = (int32_t)(target - ((uintptr_t)operand + 4)); };
  rel(stub + 18, (uintptr_t)&PlaceBatch);
  *(uint32_t*)(stub + 29) = (uint32_t)(uintptr_t)&g_end;
  rel(stub + 38, draw);
  FlushInstructionCache(GetCurrentProcess(), stub, sizeof kStub);
  uint8_t jmp[7] = {0xE9, 0, 0, 0, 0, 0x90, 0x90};
  int32_t d = (int32_t)((uintptr_t)stub - (site + 5));
  memcpy(jmp + 1, &d, 4);
  WriteMem(site, jmp, sizeof jmp);
  return true;
}

}  // namespace

void InstallPageShape() {
  if (!ConfigOn("Display", "KeepUIShape", true)) return;
  uintptr_t at[2], moved = Sym("Menu_MouseMoved"), pointer = Sym("Menu_MovePointer");
  // cvtsi2ss xmm0, [setting]; mulss xmm0, [0.01]; movss [ratio], xmm0; mov al, 1; pop esi; add esp, 10; ret
  size_t n =
      ScanAll(ExeSection(".text"), "F3 0F 2A 05 ?? ?? ?? ?? F3 0F 59 05 ?? ?? ?? ?? F3 0F 11 05 ?? ?? ?? ?? B0 01 5E 83 C4 10 C3", at, 2);
  if (n != 1 || !moved || !pointer || *(uint8_t*)(moved + 0x2A) != 0xA1) {  // mov eax, [canvas]
    Log("page shape: FAILED, code not found");
    return;
  }
  g_aspect = *(const float**)(at[0] + 20);
  g_canvas = *(uint8_t* const**)(moved + 0x2B);
  static const uint8_t kMoved[] = {0x57, 0x8B, 0x7C, 0x24, 0x14};          // push edi; mov edi, [esp+14]
  static const uint8_t kPointer[] = {0x83, 0xEC, 0x08, 0x56, 0x8B, 0xF1};  // sub esp, 8; push esi; mov esi, ecx
  g_mouseMoved = (MouseMovedFn)Detour(moved, (void*)&MouseMovedHook, sizeof kMoved, kMoved);
  if (g_mouseMoved) g_movePointer = (MovePointerFn)Detour(pointer, (void*)&MovePointerHook, sizeof kPointer, kPointer);
  Log("page shape: %s", g_movePointer && PatchScaling() ? "on" : "FAILED");
}
