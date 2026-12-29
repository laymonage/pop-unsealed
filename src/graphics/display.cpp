// Window (unsealed.ini [Display] DisplayMode: fullscreen = the game's own, borderless, windowed). The engine has a windowed mode, but it always
// ends its command line with "/fullScreen:on" (0x402547). The code gets a text with ":off" instead; the window the engine then makes (0x4017A0, 0x4D3630) has a
// title bar, client area = resolution, at 0,0. windowed: moved to the middle of the screen. borderless: no frame, as large as the screen; Direct3D
// stretches a smaller resolution to it, and the menu mouse is scaled by the client area (0xAB8D10). ForceExactResolution=1: borderless, but as large as
// the resolution. CenterWindow=0: a window that does not cover the screen goes to its top left corner instead of the middle.
// PauseInBackground: the main loop (0x8460F0) stops the game and its sound while another window is in front, if the engine's switch /allowpause is on.
// The handler of /fullScreen (0x4B9C10) gives /allowpause the same value, so ":off" stopped that too; it is switched on again behind it.
#include "graphics/display.h"
#include "core/config.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdio>
#include <cstring>

namespace {

constexpr DWORD kFramed = 0x00CA0000;  // WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX: only the game window uses this style

typedef HWND(WINAPI* CreateFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
typedef LONG(WINAPI* SetLongFn)(HWND, int, LONG);
typedef BOOL(WINAPI* SetPosFn)(HWND, HWND, int, int, int, int, UINT);
typedef BOOL(WINAPI* AdjustFn)(LPRECT, DWORD, BOOL);
CreateFn g_create;
SetLongFn g_setLong;
SetPosFn g_setPos;
AdjustFn g_adjust;
HWND g_window;
bool g_borderless;
bool g_fill;  // borderless, stretched to the whole screen
bool g_center;

bool Framed(DWORD style) { return (style & ~WS_VISIBLE) == kFramed; }

// w, h: outer size, in the windowed mode with the frame.
void Place(HWND wnd, int& x, int& y, int& w, int& h) {
  MONITORINFO mi = {sizeof mi};
  GetMonitorInfoA(MonitorFromWindow(wnd, MONITOR_DEFAULTTOPRIMARY), &mi);
  const RECT& r = g_borderless ? mi.rcMonitor : mi.rcWork;
  int sw = r.right - r.left, sh = r.bottom - r.top;
  if (g_fill) w = sw, h = sh;
  x = r.left + (g_center && w < sw ? (sw - w) / 2 : 0);  // too large: keep the title bar in reach
  y = r.top + (g_center && h < sh ? (sh - h) / 2 : 0);
}

HWND WINAPI CreateHook(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst,
                       LPVOID p) {
  bool game = !IS_INTRESOURCE(cls) && !strcmp(cls, "PrinceOfPersia");
  if (game) {
    Log("display: engine's window %d x %d", w, h);
    if (g_borderless) style = WS_POPUP;
    Place(nullptr, x, y, w, h);
  }
  HWND wnd = g_create(ex, cls, title, style, x, y, w, h, parent, menu, inst, p);
  if (game) {
    g_window = wnd;
    Log("display: window %d x %d at %d,%d", w, h, x, y);
  }
  return wnd;
}
LONG WINAPI SetLongHook(HWND wnd, int index, LONG value) {
  if (g_borderless && wnd == g_window && index == GWL_STYLE && Framed(value)) value = (LONG)(WS_POPUP | WS_VISIBLE);
  return g_setLong(wnd, index, value);
}
BOOL WINAPI SetPosHook(HWND wnd, HWND after, int x, int y, int w, int h, UINT flags) {
  if (wnd == g_window && g_window) {
    Log("display: new size %d x %d", w, h);
    Place(wnd, x, y, w, h);
  }
  return g_setPos(wnd, after, x, y, w, h, flags);
}
BOOL WINAPI AdjustHook(LPRECT r, DWORD style, BOOL menu) { return g_borderless && Framed(style) ? TRUE : g_adjust(r, style, menu); }

}  // namespace

void InstallDisplayHooks() {
  char mode[16];
  ConfigText("Display", "DisplayMode", mode, sizeof mode);
  g_borderless = !_stricmp(mode, "borderless");
  if (!g_borderless && _stricmp(mode, "windowed")) {
    if (*mode && _stricmp(mode, "fullscreen")) Log("display: unknown DisplayMode \"%s\", full screen", mode);
    return;
  }
  g_fill = g_borderless && !ConfigOn("Display", "ForceExactResolution");
  g_center = ConfigOn("Display", "CenterWindow", true);
  static const char kOn[] = "/fullScreen:on", kOff[] = "/fullScreen:off", kOffPause[] = "/fullScreen:off /allowpause:on";
  Section rd = ExeSection(".rdata");
  uintptr_t at = 0;
  for (uintptr_t p = rd.start; p + sizeof kOff <= rd.end; p++)
    if (!memcmp((void*)p, kOn, sizeof kOn)) {
      at = p;
      break;
    }
  // Used twice, before and after the switches of the game's own command line: push <text>
  char push[16];
  uintptr_t uses[3];
  const uint8_t* a = (const uint8_t*)&at;
  sprintf(push, "68 %02X %02X %02X %02X", a[0], a[1], a[2], a[3]);
  if (!at || ScanAll(ExeSection(".text"), push, uses, 3) != 2) {
    Log("display: full screen switch NOT found, full screen");
    return;
  }
  g_create = (CreateFn)HookIat("USER32.dll", "CreateWindowExA", (void*)&CreateHook, nullptr);
  g_setLong = (SetLongFn)HookIat("USER32.dll", "SetWindowLongA", (void*)&SetLongHook, nullptr);
  g_setPos = (SetPosFn)HookIat("USER32.dll", "SetWindowPos", (void*)&SetPosHook, nullptr);
  g_adjust = (AdjustFn)HookIat("USER32.dll", "AdjustWindowRect", (void*)&AdjustHook, nullptr);
  if (!g_create || !g_setLong || !g_setPos || !g_adjust) {
    Log("display: window functions NOT hooked, full screen");
    return;
  }
  SetProcessDPIAware();  // else Windows scales the window when the desktop does not run at 100 %
  bool pause = ConfigOn("Display", "PauseInBackground", true);
  const char* text = pause ? kOffPause : kOff;
  for (int i = 0; i < 2; i++) WriteMem(uses[i] + 1, &text, sizeof text);
  Log("display: %s%s%s%s", mode, g_borderless && !g_fill ? ", exact resolution" : "", g_center ? "" : ", not centred",
      pause ? ", pauses in the background" : "");
}
