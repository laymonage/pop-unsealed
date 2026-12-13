// repop PC loader: dinput8.dll proxy for Prince of Persia (2008), Steam and GOG builds.
// Load order: the OS loads us as a static import of the game exe. In DllMain the exe's IAT is
// already bound, but on Steam the .text is still SteamStub-encrypted. So DllMain only swaps the
// exe's IAT slot for KERNEL32!GetCommandLineA; the CRT calls it once, after decryption and
// before static constructors / WinMain. That call does the real init.
#include "classes.h"
#include "diag.h"
#include "dlcworld.h"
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
  if (!RedirectCall(E.ValidateCallSite, (void*)&ValidateHook)) Log("init: Validate hook FAILED");
  InstallDiag();
  InstallWorldHooks();
  Log("init: done");
}

LPSTR WINAPI GetCommandLineAHook() {
  WriteMem((uintptr_t)g_cmdSlot, &g_realGetCommandLineA, 4);
  Init();
  return g_realGetCommandLineA();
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
    g_realGetCommandLineA =
        (GetCommandLineAFn)HookIat("KERNEL32.dll", "GetCommandLineA", (void*)&GetCommandLineAHook, &g_cmdSlot);
    Log("dllmain: GetCommandLineA IAT hook %s", g_realGetCommandLineA ? "set" : "FAILED");
  }
  return TRUE;
}
