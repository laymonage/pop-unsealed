// The settings of the Ubisoft launcher in unsealed.ini [Engine]. Our own addition.
//
// The launcher writes them to HKCU\Software\Ubisoft\Prince of Persia\1.0\Engine, the game only reads them, all through one function (0x846850): from
// 0x401920 at the start, and LNG_Language from 0x401310. The keys of [Engine] have the names of the registry values, so no list is needed here. A key
// that is missing, empty or not a whole number leaves the registry's value. The registry is not changed.
// Only AspectRatioOverride is then calculated: the screen's ratio where borderless stretches the picture to the screen, else that of the resolution, if
// [Engine] has both sides of it. The launcher's belongs to its resolution: on a Steam Deck (1280 x 800) its first choice is 1280 x 720 (launcher
// 0x406CD0: the largest wide mode of at most 983,040 pixels), and stretched with 16:9 everything was too tall.
#include "extras/enginecfg.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdint>
#include <cstdlib>
#include <cstring>

namespace {

// keep: a value outside min..max gives the default (true) or the nearer end (false)
typedef int(__cdecl* ReadSettingFn)(const char* name, int missing, int min, int max, bool keep);
ReadSettingFn g_read;

bool FromIni(const char* name, int& v) {
  char text[32];
  ConfigText("Engine", name, text, sizeof text);
  if (!*text) return false;
  size_t len = strlen(text);
  if (len > 9 || strspn(text, "0123456789") != len) {
    Log("engine settings: %s=%s is not a number, ignored", name, text);
    return false;
  }
  v = atoi(text);
  return true;
}

// The registry's aspect ratio belongs to the registry's resolution. Rounded down like the launcher's (1600 x 900: 177).
bool AspectFromIni(const char* name, int& v) {
  int w, h;
  if (strcmp(name, "AspectRatioOverride") || !FromIni("ScreenResolutionWidth", w) || !FromIni("ScreenResolutionHeight", h) || !w || !h)
    return false;
  v = (int)(w * 100LL / h);
  return true;
}

// The window covers the screen whatever the resolution is (display.cpp), so the picture gets the screen's shape.
bool AspectFromScreen(const char* name, int& v) {
  char mode[16];
  ConfigText("Display", "DisplayMode", mode, sizeof mode);
  if (strcmp(name, "AspectRatioOverride") || _stricmp(mode, "borderless") || ConfigOn("Display", "ForceExactResolution")) return false;
  DEVMODEA screen = {};
  screen.dmSize = sizeof screen;
  if (!EnumDisplaySettingsA(nullptr, ENUM_CURRENT_SETTINGS, &screen) || !screen.dmPelsWidth || !screen.dmPelsHeight) return false;
  v = (int)(screen.dmPelsWidth * 100LL / screen.dmPelsHeight);
  return true;
}

int __cdecl ReadSettingHook(const char* name, int missing, int min, int max, bool keep) {
  int v;
  if (!name || !*name || !(FromIni(name, v) || AspectFromScreen(name, v) || AspectFromIni(name, v))) {
    v = g_read(name, missing, min, max, keep);
    if (name && !strncmp(name, "ScreenResolution", 16)) Log("engine settings: %s = %d, from the launcher or the game", name, v);
    return v;
  }
  if (v < min) v = keep ? missing : min;
  else if (v > max) v = keep ? missing : max;
  Log("engine settings: %s = %d", name, v);
  return v;
}

}  // namespace

void InstallEngineSettings() {
  static const uint8_t kProlog[] = {0x83, 0xEC, 0x0C, 0x56, 0x8B, 0x74, 0x24, 0x14};
  uintptr_t at = Sym("Settings_ReadInt");
  if (at) g_read = (ReadSettingFn)Detour(at, (void*)&ReadSettingHook, sizeof kProlog, kProlog);
  if (!g_read) Log("engine settings: NOT hooked, only the registry counts");
}
