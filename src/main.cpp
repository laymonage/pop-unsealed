// pop-unsealed loader: dinput8.dll proxy for Prince of Persia (2008), Steam and GOG builds.
// Load order: the OS loads us as a static import of the game exe. In DllMain the exe's IAT is
// already bound, but on Steam the .text is still SteamStub-encrypted. So DllMain only swaps the
// exe's IAT slot for KERNEL32!GetCommandLineA; the CRT calls it once, after decryption and
// before static constructors / WinMain. That call does the real init.
#include "bonus.h"
#include "classes.h"
#include "credits.h"
#include "cutscene.h"
#include "display.h"
#include "diag.h"
#include "dlcworld.h"
#include "loc.h"
#include "duel.h"
#include "effects.h"
#include "energize.h"
#include "font.h"
#include "gogfixes.h"
#include "graphs.h"
#include "hints.h"
#include "settings.h"
#include "shaders.h"
#include "traps.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>

namespace {

typedef LPSTR(WINAPI* GetCommandLineAFn)();
GetCommandLineAFn g_realGetCommandLineA;
void** g_cmdSlot;

typedef uint32_t(__thiscall* ValidateFn)(uintptr_t mgr);

uint32_t __fastcall ValidateHook(uintptr_t mgr, void*) {
  RegisterDlcClasses(mgr);
  uint32_t r = ((ValidateFn)E.Validate)(mgr);
  CheckDlcClasses();
  return r;
}

void Init() {
  Log("init: exe timestamp %08x", ExeTimestamp());
  if (!ResolveEngine()) {
    Log("init: engine not resolved, mod disabled");
    return;
  }
  if (!EpilogueInstalled()) {  // only the tweaks (display and launcher are elsewhere); the main game keeps its own code
    Log("init: the Epilogue's files are missing, tweaks only");
    InstallDiag();
    InstallCutsceneSkip();
    InstallGogFixes();
    return;
  }
  if (!RedirectCall(E.ValidateCallSite, (void*)&ValidateHook)) Log("init: Validate hook FAILED");
  InstallDiag();
  InstallWorldHooks();
  InstallLocHooks();
  InstallFontHooks();
  InstallDuelHooks();
  InstallHintHooks();
  InstallEnergizeHooks();
  InstallEffectHooks();
  InstallSettingsHooks();
  InstallCreditsHook();
  InstallGraphHooks();
  InstallTrapHooks();
  InstallShaderHooks();
  InstallBonusMenu();
  InstallOutfits();
  InstallCutsceneSkip();
  InstallGogFixes();
  Log("init: done");
}

// The game reads scimitar.ini [PC] COMMANDLINE only when its own command line is empty (0x402380). The Ubisoft
// launcher (Launcher\Launcher.exe, what Steam's Play runs) starts the game with arguments, so the ini would be
// ignored there. When the real command line has arguments, append the ini's switches to them instead.
const char* SkipProgramName(const char* p) {
  if (*p == '"') {
    for (++p; *p && *p != '"'; ++p) {}
    if (*p) ++p;
  } else {
    while (*p > ' ') ++p;
  }
  while (*p == ' ' || *p == '\t') ++p;
  return p;
}

LPSTR MergeIniCommandLine(LPSTR real) {
  static char merged[4096];
  const char* args = SkipProgramName(real);
  Log("cmdline: %s", real);
  if (!*args) return real;  // empty: the game reads scimitar.ini itself
  char exe[MAX_PATH], ini[MAX_PATH + 16], value[1024];
  GetModuleFileNameA(nullptr, exe, MAX_PATH);
  if (char* slash = strrchr(exe, '\\')) slash[1] = 0;
  wsprintfA(ini, "%sscimitar.ini", exe);
  if (!GetPrivateProfileStringA("PC", "COMMANDLINE", "", value, sizeof value, ini) || !value[0]) return real;
  if (lstrlenA(real) + 1 + lstrlenA(value) >= (int)sizeof merged) return real;
  wsprintfA(merged, "%s %s", real, value);
  Log("cmdline: launched with arguments, which make the game skip scimitar.ini; appended its COMMANDLINE: %s", value);
  return merged;
}

LPSTR WINAPI GetCommandLineAHook() {
  WriteMem((uintptr_t)g_cmdSlot, &g_realGetCommandLineA, 4);
  Init();
  InstallDisplayHooks();
  return MergeIniCommandLine(g_realGetCommandLineA());
}

HMODULE g_realDinput;

}  // namespace

extern "C" HRESULT WINAPI Proxy_DirectInput8Create(HINSTANCE inst, DWORD ver, const void* riid, void** out, void* outer) {
  typedef HRESULT(WINAPI * Fn)(HINSTANCE, DWORD, const void*, void**, void*);
  if (!g_realDinput) {
    char path[MAX_PATH];
    GetSystemDirectoryA(path, MAX_PATH);  // SysWOW64 for this 32-bit process
    strcat(path, "\\dinput8.dll");
    g_realDinput = LoadLibraryA(path);
  }
  auto fn = g_realDinput ? (Fn)GetProcAddress(g_realDinput, "DirectInput8Create") : nullptr;
  return fn ? fn(inst, ver, riid, out, outer) : E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(inst);
    LogOpen();
    g_realGetCommandLineA = (GetCommandLineAFn)HookIat("KERNEL32.dll", "GetCommandLineA", (void*)&GetCommandLineAHook, &g_cmdSlot);
    Log("dllmain: GetCommandLineA IAT hook %s", g_realGetCommandLineA ? "set" : "FAILED");
  }
  return TRUE;
}
