// Fixes of the later Steam exe (2008-11-18) that the GOG exe (2008-11-12) lacks.
#include "gogfixes.h"
#include "log.h"
#include "patch.h"
#include <windows.h>

// OperatorBillboardViewPlane turns an effect towards the camera (GOG 0x9855B0, Steam 0x985A80). It reads the camera singleton
// [0xF454A0], which is gone once the game shuts down, while a worker thread still updates the effects: closing the game
// during the Epilogue's opening crashed (read of 0 at GOG 0x40787B). Steam added `test eax, eax; je <no rotation>`; so do we.
void InstallGogFixes() {
  // jne <no rotation>; mov eax, [camera]; push eax; lea ecx, [esp+74]; call Matrix_Copy   (Steam has the test in between: no match)
  uintptr_t at[2];
  size_t n = ScanAll(ExeSection(".text"), "0F 85 ?? ?? ?? ?? A1 ?? ?? ?? ?? 50 8D 4C 24 74 E8", at, 2);
  if (n != 1) {
    if (n) Log("gog fixes: billboard code found %u times, not patched", (unsigned)n);
    return;
  }
  uintptr_t noRotation = at[0] + 6 + *(int32_t*)(at[0] + 2), load = at[0] + 6, back = load + 10;
  auto* stub = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  if (!stub) return;
  auto rel = [](uint8_t* operand, uintptr_t target) { *(int32_t*)operand = (int32_t)(target - ((uintptr_t)operand + 4)); };
  memcpy(stub, (void*)load, 5);                                   // mov eax, [camera]
  stub[5] = 0x85; stub[6] = 0xC0;                                 // test eax, eax
  stub[7] = 0x0F; stub[8] = 0x84; rel(stub + 9, noRotation);      // je <no rotation>
  memcpy(stub + 13, (void*)(load + 5), 5);                        // push eax; lea ecx, [esp+74]
  stub[18] = 0xE9; rel(stub + 19, back);                          // jmp back to the call
  FlushInstructionCache(GetCurrentProcess(), stub, 32);
  uint8_t jmp[10] = {0xE9, 0, 0, 0, 0, 0x90, 0x90, 0x90, 0x90, 0x90};
  int32_t d = (int32_t)((uintptr_t)stub - (load + 5));
  memcpy(jmp + 1, &d, 4);
  WriteMem(load, jmp, sizeof jmp);
  Log("gog fixes: billboard without a camera ok (%08x)", (unsigned)load);
}
