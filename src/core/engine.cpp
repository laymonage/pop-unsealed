#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cstring>

Engine E;

#include "core/sigs_generated.h"

static uintptr_t g_sym[kSigCount];

uintptr_t Sym(const char* name) {
  for (int i = 0; i < kSigCount; i++)
    if (strcmp(kSigs[i].name, name) == 0) return g_sym[i];
  Log("Sym: unknown name %s", name);
  return 0;
}

// Every engine address comes from a byte signature (tools/pcsig.py) that matches exactly once
// in .text of both the Steam (decrypted) and GOG builds.
bool ResolveEngine() {
  uint32_t ts = ExeTimestamp();
  E.build = ts == 0x492309b0 ? "steam" : ts == 0x491b2932 ? "gog" : "unknown";
  Section text = ExeSection(".text");
  bool ok = true;
  for (int i = 0; i < kSigCount; i++) {
    const SigDef& d = kSigs[i];
    uintptr_t m[2];
    size_t n = ScanAll(text, d.pattern, m, 2);
    if (n != 1) {
      Log("sig %s: %u matches", d.name, (unsigned)n);
      ok = false;
      continue;
    }
    uintptr_t a = m[0] + d.operand_off;
    if (d.kind == 1) a = *(uint32_t*)a;
    else if (d.kind == 3) a = a + 5 + *(int32_t*)(a + 1);
    g_sym[i] = a;
  }
  if (!ok) return false;
  E.RegisterClassFn = Sym("ClassManager_RegisterClass");
  E.Validate = Sym("ClassManager_Validate");
  E.ValidateCallSite = Sym("RegisterClasses_ValidateCall");
  E.ReadObject = Sym("ReadObject");
  E.CreateObject = Sym("CreateObject");
  E.ReadU32s = Sym("Ser_ReadU32Array");
  E.Refill = Sym("Ser_Refill");
  E.ClassAlloc = Sym("Alloc");
  E.ClassMgr = Sym("g_ClassManager");
  E.ObjMgrPtr = Sym("g_ObjectManagerPtr");
  // Sanity: the Validate call site must call Validate.
  const uint8_t* p = (const uint8_t*)E.ValidateCallSite;
  if (p[0] != 0xE8 || E.ValidateCallSite + 5 + *(int32_t*)(p + 1) != E.Validate) {
    Log("ResolveEngine: Validate call site mismatch");
    return false;
  }
  Log("engine: build=%s (%08x), %d symbols, ReadObject=%08x ClassMgr=%08x", E.build, ts, kSigCount, (unsigned)E.ReadObject,
      (unsigned)E.ClassMgr);
  return true;
}

struct ClassEntry {
  uint32_t id;
  ClassDesc* desc;
};

ClassDesc* FindClass(uint32_t id) {
  auto* data = *(ClassEntry**)(E.ClassMgr + 8);
  uint32_t n = *(uint32_t*)(E.ClassMgr + 12) & 0x3fff;
  for (uint32_t i = 0; i < n; i++)
    if (data[i].id == id) return data[i].desc;
  return nullptr;
}

typedef void(__thiscall* RefillFn)(Serializer*);
typedef void(__thiscall* ReadObjectFn)(Serializer*, void**);

void SerRead(Serializer* s, void* dst, uint32_t n) {
  auto* d = (uint8_t*)dst;
  while (n) {
    if (s->cur == s->end) {
      if (!s->left) {
        Log("SerRead: out of data (%u bytes short)", n);
        memset(d, 0, n);
        return;
      }
      ((RefillFn)E.Refill)(s);
    }
    uint32_t k = (uint32_t)(s->end - s->cur);
    if (k > n) k = n;
    memcpy(d, s->cur, k);
    s->cur += k;
    d += k;
    n -= k;
  }
}

uint32_t SerPos(Serializer* s) { return s->payloadSize - s->left - (uint32_t)(s->end - s->cur); }

void* SerReadObject(Serializer* s, void** out) {
  ((ReadObjectFn)E.ReadObject)(s, out);
  return *out;
}

void ReleaseLoaded(void*& handle) {
  if (!handle) return;
  if (!(InterlockedDecrement((volatile LONG*)((uint8_t*)handle + 8)) & 0xe0ffffff))
    ((void(__thiscall*)(void*, void*))Sym("LoadedObj_LastRelease"))((void*)Sym("g_LoadedObjRegistry"), handle);
  handle = nullptr;
}
