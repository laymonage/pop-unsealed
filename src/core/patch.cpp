#include "core/patch.h"
#include "core/log.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>

static uint8_t* ExeBase() { return (uint8_t*)GetModuleHandleA(nullptr); }
static IMAGE_NT_HEADERS* Nt() {
  auto* b = ExeBase();
  return (IMAGE_NT_HEADERS*)(b + ((IMAGE_DOS_HEADER*)b)->e_lfanew);
}

uint32_t ExeTimestamp() { return Nt()->FileHeader.TimeDateStamp; }

Section ExeSection(const char* name) {
  auto* nt = Nt();
  auto* sec = IMAGE_FIRST_SECTION(nt);
  for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
    if (strncmp((const char*)sec->Name, name, 8) == 0) {
      uintptr_t s = (uintptr_t)ExeBase() + sec->VirtualAddress;
      return {s, s + sec->Misc.VirtualSize};
    }
  }
  return {0, 0};
}

static int ParsePattern(const char* p, uint8_t* bytes, uint8_t* mask, int max) {
  int n = 0;
  while (*p && n < max) {
    if (*p == ' ') {
      p++;
      continue;
    }
    if (p[0] == '?') {
      bytes[n] = 0;
      mask[n++] = 0;
      p += (p[1] == '?') ? 2 : 1;
      continue;
    }
    char h[3] = {p[0], p[1], 0};
    bytes[n] = (uint8_t)strtoul(h, nullptr, 16);
    mask[n++] = 1;
    p += 2;
  }
  return n;
}

size_t ScanAll(Section s, const char* pattern, uintptr_t* out, size_t max) {
  uint8_t b[256], m[256];
  int n = ParsePattern(pattern, b, m, 256);
  int first = 0;
  while (first < n && !m[first]) first++;
  size_t found = 0;
  if (n == 0 || first == n) return 0;
  for (uintptr_t a = s.start; a + n <= s.end; a++) {
    const uint8_t* p = (const uint8_t*)a;
    if (p[first] != b[first]) continue;
    int i = 0;
    for (; i < n; i++)
      if (m[i] && p[i] != b[i]) break;
    if (i == n) {
      if (found < max) out[found] = a;
      found++;
    }
  }
  return found;
}

void WriteMem(uintptr_t addr, const void* data, size_t n) {
  DWORD old;
  VirtualProtect((void*)addr, n, PAGE_EXECUTE_READWRITE, &old);
  memcpy((void*)addr, data, n);
  VirtualProtect((void*)addr, n, old, &old);
  FlushInstructionCache(GetCurrentProcess(), (void*)addr, n);
}

uintptr_t RedirectCall(uintptr_t site, const void* target) {
  const uint8_t* p = (const uint8_t*)site;
  if (p[0] != 0xE8) {
    Log("RedirectCall: %08x is not a call (%02x)", (unsigned)site, p[0]);
    return 0;
  }
  uintptr_t old = site + 5 + *(int32_t*)(p + 1);
  int32_t rel = (int32_t)((uintptr_t)target - (site + 5));
  WriteMem(site + 1, &rel, 4);
  return old;
}

void* Detour(uintptr_t addr, const void* hook, size_t stolen, const uint8_t* expect) {
  if (expect && memcmp((void*)addr, expect, stolen) != 0) {
    Log("Detour: unexpected bytes at %08x", (unsigned)addr);
    return nullptr;
  }
  auto* tramp = (uint8_t*)VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
  memcpy(tramp, (void*)addr, stolen);
  tramp[stolen] = 0xE9;
  *(int32_t*)(tramp + stolen + 1) = (int32_t)((addr + stolen) - ((uintptr_t)tramp + stolen + 5));
  uint8_t jmp[16];
  memset(jmp, 0x90, sizeof jmp);
  jmp[0] = 0xE9;
  *(int32_t*)(jmp + 1) = (int32_t)((uintptr_t)hook - (addr + 5));
  WriteMem(addr, jmp, stolen);
  return tramp;
}

void* HookIat(const char* dll, const char* func, void* hook, void*** slotOut) {
  uint8_t* base = ExeBase();
  auto& dir = Nt()->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
  for (auto* d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
    if (_stricmp((const char*)(base + d->Name), dll) != 0) continue;
    auto* names = (IMAGE_THUNK_DATA*)(base + (d->OriginalFirstThunk ? d->OriginalFirstThunk : d->FirstThunk));
    auto* slots = (void**)(base + d->FirstThunk);
    for (int i = 0; names[i].u1.AddressOfData; i++) {
      if (IMAGE_SNAP_BY_ORDINAL(names[i].u1.Ordinal)) continue;
      auto* ibn = (IMAGE_IMPORT_BY_NAME*)(base + names[i].u1.AddressOfData);
      if (strcmp((const char*)ibn->Name, func) != 0) continue;
      void* old = slots[i];
      WriteMem((uintptr_t)&slots[i], &hook, 4);
      if (slotOut) *slotOut = &slots[i];
      return old;
    }
  }
  return nullptr;
}
