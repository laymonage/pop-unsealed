#pragma once
#include <cstddef>
#include <cstdint>

// Exe image helpers (the game exe = GetModuleHandle(nullptr)).
struct Section {
  uintptr_t start, end;
};
Section ExeSection(const char* name);
uint32_t ExeTimestamp();

// Pattern "8B 0D ?? ?? ?? ?? 56": returns every match in [s.start, s.end).
size_t ScanAll(Section s, const char* pattern, uintptr_t* out, size_t max);

void WriteMem(uintptr_t addr, const void* data, size_t n);
// Rewrites `call rel32` at site to call target; returns the old target (0 if site is not E8).
uintptr_t RedirectCall(uintptr_t site, const void* target);
// 5-byte jmp detour. `stolen` = length of whole instructions at addr (>= 5) that contain no
// relative operands; `expect` (same length) is checked first. Returns trampoline or nullptr.
void* Detour(uintptr_t addr, const void* hook, size_t stolen, const uint8_t* expect);
// Replaces the exe's IAT entry for dll!func; returns the old pointer (or nullptr).
void* HookIat(const char* dll, const char* func, void* hook, void*** slotOut);
