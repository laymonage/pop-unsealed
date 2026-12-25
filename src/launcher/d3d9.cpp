// d3d9.dll for the game's Launcher folder. Steam and the GOG shortcut run Launcher\Launcher.exe, which shows a window with a "Launch
// the game!" button and then starts "<game exe> /fullscreen". The launcher loads d3d9.dll (one function) from its own folder first.
// With unsealed.ini [Launcher] Skip=1 this DLL replaces the launcher's entry point: start the game, exit. Otherwise it only passes
// Direct3DCreate9 on to the real DLL.
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cwchar>

static wchar_t g_dir[MAX_PATH];  // game folder with a backslash at the end

static bool StartGame() {
  static const wchar_t* const kExes[] = {L"Prince of Persia.exe", L"PrinceOfPersia_Launcher.exe"};  // GOG has both, the first is the game
  for (const wchar_t* exe : kExes) {
    wchar_t path[MAX_PATH + 40], cmd[MAX_PATH + 64];
    lstrcpyW(path, g_dir);
    lstrcatW(path, exe);
    if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) continue;
    wsprintfW(cmd, L"\"%s\" /fullscreen", path);
    STARTUPINFOW si = {sizeof si};
    PROCESS_INFORMATION pi;
    if (!CreateProcessW(path, cmd, nullptr, nullptr, FALSE, 0, nullptr, g_dir, &si, &pi)) return false;
    AllowSetForegroundWindow(pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
  }
  return false;
}

static uint8_t g_saved[5];
static uint8_t* g_entry;
static void WriteEntry(const uint8_t (&code)[5]) {
  DWORD old;
  if (!VirtualProtect(g_entry, 5, PAGE_EXECUTE_READWRITE, &old)) return;
  memcpy(g_entry, code, 5);
  VirtualProtect(g_entry, 5, old, &old);
  FlushInstructionCache(GetCurrentProcess(), g_entry, 5);
}

static void Entry() {
  if (StartGame()) ExitProcess(0);
  WriteEntry(g_saved);  // the game did not start: show the launcher
  ((void (*)())g_entry)();
}

extern "C" void* WINAPI Proxy_Direct3DCreate9(UINT version) {
  static void*(WINAPI * real)(UINT);
  if (!real) {
    wchar_t path[MAX_PATH + 16];
    GetSystemDirectoryW(path, MAX_PATH);
    lstrcatW(path, L"\\d3d9.dll");
    HMODULE dll = LoadLibraryW(path);
    if (dll) real = (void*(WINAPI*)(UINT))GetProcAddress(dll, "Direct3DCreate9");
  }
  return real ? real(version) : nullptr;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason != DLL_PROCESS_ATTACH) return TRUE;
  DisableThreadLibraryCalls(inst);
  DWORD n = GetModuleFileNameW(nullptr, g_dir, MAX_PATH);
  if (!n || n >= MAX_PATH) return TRUE;
  wchar_t* name = wcsrchr(g_dir, L'\\');
  if (!name || _wcsicmp(name + 1, L"Launcher.exe")) return TRUE;
  *name = 0;
  wchar_t* up = wcsrchr(g_dir, L'\\');
  if (!up) return TRUE;
  up[1] = 0;
  wchar_t ini[MAX_PATH + 16];
  lstrcpyW(ini, g_dir);
  lstrcatW(ini, L"unsealed.ini");
  if (!GetPrivateProfileIntW(L"Launcher", L"Skip", 0, ini)) return TRUE;
  auto* base = (uint8_t*)GetModuleHandleW(nullptr);
  auto* nt = (IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew);
  g_entry = base + nt->OptionalHeader.AddressOfEntryPoint;
  memcpy(g_saved, g_entry, 5);
  uint8_t jump[5] = {0xE9};
  *(int32_t*)(jump + 1) = (int32_t)((uint8_t*)&Entry - (g_entry + 5));
  WriteEntry(jump);  // the game is started after the loader is done, not from DllMain
  return TRUE;
}
