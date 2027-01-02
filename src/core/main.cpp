// pop-unsealed loader: dinput8.dll proxy for Prince of Persia (2008), Steam and GOG builds.
// Renamed to unsealed.asi it also works under the ASI loader of another mod, if that loads it before the CRT asks for the command line
// (Ultimate ASI Loader does).
// Load order: the OS loads us as a static import of the game exe. In DllMain the exe's IAT is
// already bound, but on Steam the .text is still SteamStub-encrypted. So DllMain only waits for the CRT's
// call of KERNEL32!GetCommandLineA, once, after decryption and before static constructors / WinMain.
// That call does the real init. It is caught twice: in the exe's IAT slot, and at the start of the function
// itself, because Ultimate ASI Loader (as d3d9.dll, say) puts the original slots back and our hook was gone.
#include "ui/bonus.h"
#include "dlc/classes.h"
#include "ui/credits.h"
#include "input/buttons.h"
#include "extras/framesteps.h"
#include "extras/gametitle.h"
#include "extras/cutscene.h"
#include "graphics/display.h"
#include "extras/enginecfg.h"
#include "graphics/framelimit.h"
#include "input/controllerview.h"
#include "input/hotplug.h"
#include "extras/menuclock.h"
#include "graphics/texfilter.h"
#include "graphics/posteffects.h"
#include "graphics/drawdistance.h"
#include "graphics/shadows.h"
#include "graphics/fov.h"
#include "core/diag.h"
#include "dlc/dlcworld.h"
#include "ui/loc.h"
#include "fight/duel.h"
#include "world/effects.h"
#include "world/energize.h"
#include "ui/font.h"
#include "extras/gog.h"
#include "extras/menuspeed.h"
#include "extras/savenotice.h"
#include "trainer/trainer.h"
#include "graphics/pageshape.h"
#include "dlc/graphs.h"
#include "ui/hints.h"
#include "fight/settings.h"
#include "dlc/shaders.h"
#include "extras/steam.h"
#include "world/traps.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/testinput.h"
#include "core/routelog.h"
#include <windows.h>
#include <intrin.h>
#include <cstring>
#include <string>

namespace {

typedef LPSTR(WINAPI* GetCommandLineAFn)();
GetCommandLineAFn g_realGetCommandLineA;
void** g_cmdSlot;
uint8_t* g_cmdFunc;  // KERNEL32!GetCommandLineA, its first bytes replaced by a jump
uint8_t g_cmdSaved[5];
char* g_cmdLine;

typedef uint32_t(__thiscall* ValidateFn)(uintptr_t mgr);

uint32_t __fastcall ValidateHook(uintptr_t mgr, void*) {
  RegisterDlcClasses(mgr);
  uint32_t r = ((ValidateFn)E.Validate)(mgr);
  CheckDlcClasses();
  return r;
}

// Everything that also works without the Epilogue (display, launcher and Steam overlay are elsewhere)
void InstallImprovements() {
  InstallSkins();
  InstallArtworks();
  InstallRouteLog();  // before the cutscenes, which report to it
  InstallCutsceneSkip();
  InstallFrameLimit();
  InstallFrameSteps();
  InstallControllerHotplug();
  InstallMenuClock();
  InstallSaveNotice();
  InstallTextureFilter();
  InstallPostEffects();
  InstallFieldOfView();
  InstallDrawDistance();
  InstallShadows();
  InstallGogFixes();
  InstallMenuSpeed();
  InstallPageShape();
  InstallButtonIcons();
  InstallGameTitle();
  InstallControllerView();  // after the two before it: uses the pack of the icons and the same hook as the title
  InstallTrainer();
  InstallRoutePlay();
}

// Copies of the game without some of its files exist, for example with the voices of one language only. Every complete copy has these
// (Steam, GOG, and Ubisoft Connect; the same list is in tools/setup.py).
void LogMissingFiles() {
  static const char* const kFiles[] = {"",
                                       "_DE",
                                       "_Default",
                                       "_Ext",
                                       "_HC",
                                       "_JCT",
                                       "_lod",
                                       "_LR",
                                       "_OB",
                                       "_POP0WORLD",
                                       "_POP0WORLD_Ext",
                                       "_RC",
                                       "_StreamedSounds",
                                       "_StreamedSoundsEng",
                                       "_StreamedSoundsFre",
                                       "_StreamedSoundsGer",
                                       "_StreamedSoundsIta",
                                       "_StreamedSoundsSpa"};
  char dir[MAX_PATH];
  DWORD n = GetModuleFileNameA(nullptr, dir, MAX_PATH);
  char* slash = n && n < MAX_PATH ? strrchr(dir, '\\') : nullptr;
  if (!slash) return;
  slash[1] = 0;
  std::string missing;
  for (const char* f : kFiles) {
    std::string name = std::string("DataPC") + f + ".forge";
    if (GetFileAttributesA((dir + name).c_str()) == INVALID_FILE_ATTRIBUTES) missing += " " + name;
  }
  if (!missing.empty()) Log("game files: the game is not complete, missing:%s", missing.c_str());
}

void Init() {
  Log("init: exe timestamp %08x", ExeTimestamp());
  LogMissingFiles();
  if (!ResolveEngine()) {
    Log("init: engine not resolved, mod disabled");
    return;
  }
  if (!EpilogueInstalled()) {  // the main game keeps its own code
    Log("init: the Epilogue's files are missing, improvements only");
    InstallDiag();
    InstallImprovements();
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
  InstallImprovements();
  InstallTestInput();  // last: around the hooks of the window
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

LPSTR WINAPI GetCommandLineAHook();

LPSTR Start() {
  if (g_cmdSlot && *g_cmdSlot == (void*)&GetCommandLineAHook) WriteMem((uintptr_t)g_cmdSlot, &g_realGetCommandLineA, 4);
  if (g_cmdFunc) WriteMem((uintptr_t)g_cmdFunc, g_cmdSaved, sizeof g_cmdSaved);
  Init();
  InstallEngineSettings();
  InstallDisplayHooks();
  InstallSteamOverlay();
  return MergeIniCommandLine(g_cmdLine);
}

LPSTR WINAPI GetCommandLineAHook() { return Start(); }

// Other DLLs and SteamStub may call it too, before the game's code is there: only a call from .text counts.
LPSTR WINAPI GetCommandLineAFuncHook() {
  auto* exe = (uint8_t*)GetModuleHandleA(nullptr);
  auto* text = IMAGE_FIRST_SECTION((IMAGE_NT_HEADERS*)(exe + ((IMAGE_DOS_HEADER*)exe)->e_lfanew));
  size_t at = (uint8_t*)_ReturnAddress() - exe;
  return at - text->VirtualAddress < text->Misc.VirtualSize ? Start() : g_cmdLine;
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
    char once[40];
    wsprintfA(once, "unsealed_loader_%lu", GetCurrentProcessId());
    CreateMutexA(nullptr, FALSE, once);                       // kept until the process ends
    if (GetLastError() == ERROR_ALREADY_EXISTS) return TRUE;  // there as dinput8.dll and as .asi: only the first one works
    LogOpen();
    g_realGetCommandLineA = (GetCommandLineAFn)HookIat("KERNEL32.dll", "GetCommandLineA", (void*)&GetCommandLineAHook, &g_cmdSlot);
    Log("dllmain: GetCommandLineA IAT hook %s", g_realGetCommandLineA ? "set" : "FAILED");
    g_cmdLine = GetCommandLineA();
    if (auto* f = (uint8_t*)GetProcAddress(GetModuleHandleA("KERNEL32.dll"), "GetCommandLineA")) {
      uint8_t jump[5] = {0xE9};
      *(int32_t*)(jump + 1) = (int32_t)((uint8_t*)&GetCommandLineAFuncHook - (f + 5));
      memcpy(g_cmdSaved, f, sizeof g_cmdSaved);
      WriteMem((uintptr_t)f, jump, sizeof jump);
      g_cmdFunc = f;
    }
  }
  return TRUE;
}
