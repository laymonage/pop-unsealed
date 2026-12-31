// Cheats (unsealed.ini [Trainer], all off by default). Our own addition, in the main game and in the Epilogue.
#include "trainer/trainer.h"
#include "core/config.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>

namespace {

// The game thread asks for messages at least once a frame. dlcworld.cpp does the same for the Epilogue, but only if its files are installed.
typedef int(WINAPI* PeekFn)(void* msg, void* wnd, UINT a, UINT b, UINT c);
PeekFn g_peek;
int WINAPI PeekHook(void* msg, void* wnd, UINT a, UINT b, UINT c) {
  NoclipTick();
  FreeCamTick();
  return g_peek(msg, wnd, a, b, c);
}

}  // namespace

void InstallTrainer() {
  if (ConfigOn("Trainer", "NoDamage")) InstallNoDamage();
  if (ConfigOn("Trainer", "ElikaNeverDown")) InstallElikaUp();
  if (ConfigOn("Trainer", "OneHitKill")) InstallOneHitKill();
  bool noclip = InstallNoclip(), freeCam = InstallFreeCam();
  if (noclip || freeCam) {
    g_peek = (PeekFn)HookIat("USER32.dll", "PeekMessageA", (void*)&PeekHook, nullptr);
    if (!g_peek) Log("trainer: FAILED (no PeekMessageA import)");
  }
}
