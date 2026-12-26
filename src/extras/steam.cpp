// Steam overlay (unsealed.ini [Steam] Overlay). Our own addition, off by default.
//
// Steam's data for this game has "disableoverlay" = 1. Steam still loads its gameoverlayrenderer.dll into the game, which hooks Direct3D and
// asks Steam to start the overlay's program (gameoverlayui64.exe), but Steam never does. So we start it, with Steam's own arguments; it
// connects to the renderer in the game and ends with the game. Nothing of Steam is changed. Without Steam (GOG) the DLL is not there and
// nothing happens.
//
// Two things of the game do not fit the overlay:
// - Its window procedure (0x4015D0) takes WM_CAPTURECHANGED for a lost focus and switches its input off until the next WM_SETFOCUS. The overlay
//   captures the mouse and lets go of it when it closes, so the game had no controls until the player switched windows. The game never captures
//   the mouse itself, and a lost focus has its own message (WM_KILLFOCUS), so that check is skipped.
// - It sees Shift+Tab before the overlay is open, and Tab opens the map. So Tab pressed while Shift is held is kept from it.
#include "extras/steam.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <tlhelp32.h>
#include <cstdio>
#include <cstring>

namespace {

ULONGLONG Started(HANDLE process) {
  FILETIME made, x, y, z;
  if (!GetProcessTimes(process, &made, &x, &y, &z)) return 0;
  return (ULONGLONG)made.dwHighDateTime << 32 | made.dwLowDateTime;
}

// Steam may start it after all, one day: an overlay program younger than the game is most likely ours.
bool OverlayRuns() {
  HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
  if (snap == INVALID_HANDLE_VALUE) return false;
  PROCESSENTRY32 e = {sizeof e};
  bool runs = false;
  for (BOOL ok = Process32First(snap, &e); ok && !runs; ok = Process32Next(snap, &e)) {
    if (_strnicmp(e.szExeFile, "gameoverlayui", 13)) continue;
    if (HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, e.th32ProcessID)) {
      runs = Started(p) > Started(GetCurrentProcess());
      CloseHandle(p);
    }
  }
  CloseHandle(snap);
  return runs;
}

BOOL CALLBACK FindWindowOfGame(HWND w, LPARAM found) {
  DWORD pid = 0;
  GetWindowThreadProcessId(w, &pid);
  if (pid != GetCurrentProcessId() || !IsWindowVisible(w)) return TRUE;
  *(bool*)found = true;
  return FALSE;
}

typedef HRESULT(__thiscall* ReadFn)(uint8_t* device, int buffer);
ReadFn g_readKeys;
volatile bool g_running;  // the overlay was started
bool g_tab, g_hotkey;

HRESULT __fastcall ReadKeysHook(uint8_t* device, void*, int buffer) {
  constexpr int kState = 0x428, kKeys = 256;  // two buffers of DirectInput's 256 keys
  constexpr int kTab = 0x0F, kLeftShift = 0x2A, kRightShift = 0x36;
  HRESULT r = g_readKeys(device, buffer);
  if (r < 0 || !g_running) return r;
  uint8_t* keys = device + kState + buffer * kKeys;
  bool tab = keys[kTab] & 0x80;
  if (tab && !g_tab) g_hotkey = (keys[kLeftShift] | keys[kRightShift]) & 0x80;
  g_tab = tab;
  if (tab && g_hotkey) keys[kTab] = 0;
  return r;
}

void HookInput() {
  static const uint8_t kCapture[] = {0x81, 0xFF, 0x15, 0x02, 0x00, 0x00, 0x75};  // cmp edi, WM_CAPTURECHANGED; jne
  static const uint8_t kRead[] = {0x83, 0xB9, 0x14, 0x04, 0x00, 0x00, 0x00}, kJmp = 0xEB;
  uintptr_t capture = Sym("Game_WndProc");
  if (capture) capture += 0x156;
  bool known = capture && !memcmp((void*)capture, kCapture, sizeof kCapture);
  if (known) WriteMem(capture + 6, &kJmp, 1);
  g_readKeys = (ReadFn)Detour(Sym("Keyboard_Read"), (void*)&ReadKeysHook, sizeof kRead, kRead);
  Log("steam: input hooks %s %s", known ? "ok" : "FAIL", g_readKeys ? "ok" : "FAIL");
}

DWORD WINAPI OverlayThread(void*) {
  bool window = false;
  for (int i = 0; i < 240 && !window; i++) {
    Sleep(250);
    EnumWindows(&FindWindowOfGame, (LPARAM)&window);
  }
  HMODULE renderer = GetModuleHandleA("gameoverlayrenderer.dll");
  if (!window || !renderer) {
    Log("steam: no overlay, %s", window ? "the game was not started by Steam" : "no window");
    return 0;
  }
  Sleep(4000);  // the renderer is ready once the game has its Direct3D device
  if (OverlayRuns()) {
    g_running = true;
    Log("steam: the overlay runs already");
    return 0;
  }
  char dir[MAX_PATH], exe[MAX_PATH + 32], cmd[MAX_PATH + 200], game[32];
  DWORD n = GetModuleFileNameA(renderer, dir, MAX_PATH), steam = 0, size = sizeof steam;
  char* slash = n && n < MAX_PATH ? strrchr(dir, '\\') : nullptr;
  if (!slash) return 0;
  *slash = 0;
  static const char* const kExes[] = {"gameoverlayui64.exe", "GameOverlayUI.exe"};  // the second one: older versions of Steam
  bool there = false;
  for (const char* name : kExes) {
    sprintf(exe, "%s\\%s", dir, name);
    if ((there = GetFileAttributesA(exe) != INVALID_FILE_ATTRIBUTES)) break;
  }
  if (!there) {
    Log("steam: overlay program not found in %s", dir);
    return 0;
  }
  RegGetValueA(HKEY_CURRENT_USER, "Software\\Valve\\Steam\\ActiveProcess", "pid", RRF_RT_REG_DWORD, nullptr, &steam, &size);
  DWORD len = GetEnvironmentVariableA("SteamGameId", game, sizeof game);
  if (!len || len >= sizeof game || strspn(game, "0123456789") != len) strcpy(game, "19980");
  sprintf(cmd, "\"%s\" -pid %lu -steampid %lu -manuallyclearframes 0 -gameid %s", exe, GetCurrentProcessId(), steam, game);
  STARTUPINFOA si = {sizeof si};
  PROCESS_INFORMATION pi;
  if (!CreateProcessA(exe, cmd, nullptr, nullptr, FALSE, 0, nullptr, dir, &si, &pi)) {
    Log("steam: overlay NOT started, error %lu", GetLastError());
    return 0;
  }
  bool ended = WaitForSingleObject(pi.hProcess, 3000) == WAIT_OBJECT_0;
  g_running = !ended;
  Log("steam: overlay %s (pid %lu)", ended ? "started, but ended at once" : "started", pi.dwProcessId);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return 0;
}

}  // namespace

void InstallSteamOverlay() {
  if (!ConfigOn("Steam", "Overlay")) return;
  char renderer[MAX_PATH];  // tests start the game without Steam, which then does not load its renderer
  DWORD n = GetEnvironmentVariableA("UNSEALED_TEST_OVERLAY", renderer, sizeof renderer);
  if (n && n < sizeof renderer) Log("steam: test, renderer %s", LoadLibraryA(renderer) ? "loaded" : "NOT loaded");
  HookInput();
  if (HANDLE t = CreateThread(nullptr, 0, &OverlayThread, nullptr, 0, nullptr)) CloseHandle(t);
}
