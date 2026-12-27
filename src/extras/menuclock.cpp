// Menus at more than 1000 frames per second. Our own fix, always on.
//
// The menu manager's update (0xABA8B0) hands the frame's time to the pages as whole milliseconds and drops the rest (0xABA9D2). Above
// 1000 fps that is 0: pages, pop-ups and the loading screen stand still, and the game waits for them for ever. Below, they run a little
// too slowly. Here the rest is kept for the next frame.
#include "extras/menuclock.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstring>

namespace {

float g_rest;  // ms, 0 to 1

// Instead of `fistp qword ptr [esp+18h]; mov ebp, [esp+18h]`, with st0 = ms and the FPU set to truncate. The code after it still needs
// the flags and xmm0 to xmm2.
__declspec(naked) void KeepRest() {
  __asm {
    pushfd
    push eax
    fadd dword ptr [g_rest]
    fld st(0)
    fistp qword ptr [esp + 24h]
    fild qword ptr [esp + 24h]
    fsubp st(1), st
    fstp dword ptr [g_rest]
    mov eax, dword ptr [g_rest]
    and eax, 7FFFFFFFh
    cmp eax, 3F800000h  // 1.0; not a number or infinite after a time scale of 0: must not stay
    jb good
    mov dword ptr [g_rest], 0
  good:
    pop eax
    popfd
    mov ebp, [esp + 1Ch]
    ret
  }
}

}  // namespace

void InstallMenuClock() {
  static const uint8_t kCode[] = {0xDF, 0x7C, 0x24, 0x18, 0x8B, 0x6C, 0x24, 0x18, 0x89, 0x6C, 0x24, 0x18};  // the last one stays
  uintptr_t at = Sym("MenuMgr_Update");
  int i = 0;
  while (at && i < 0x200 && memcmp((void*)(at + i), kCode, sizeof kCode)) i++;
  if (!at || i == 0x200) {
    Log("menu clock: FAILED, code not found");
    return;
  }
  at += i;
  uint8_t call[8] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 0x90};
  int32_t rel = (int32_t)((uintptr_t)&KeepRest - (at + 5));
  memcpy(call + 1, &rel, 4);
  WriteMem(at, call, sizeof call);
  Log("menu clock: ok");
}
