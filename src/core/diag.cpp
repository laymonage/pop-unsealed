#include "core/diag.h"
#include "ui/loc.h"
#include "dlc/classes.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <intrin.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <initializer_list>

namespace {

struct Rec {
  uint32_t classId, objId;
  void* obj;
};
constexpr int kRing = 16;
Rec g_ring[kRing];
volatile LONG g_ringPos;
volatile LONG g_avCount;

typedef void*(__thiscall* CreateObjectFn)(uintptr_t mgr, uint32_t classId, uint32_t objId);
CreateObjectFn g_createTramp;

uint32_t g_unknown[64];
int g_unknownCount;

void* __fastcall CreateObjectHook(uintptr_t mgr, void*, uint32_t classId, uint32_t objId) {
  void* obj = g_createTramp(mgr, classId, objId);
  LONG i = InterlockedIncrement(&g_ringPos) % kRing;
  g_ring[i] = {classId, objId, obj};
  if (obj && (classId == 0x6e3c9c6f || classId == 0x4cf9455e || classId == 0x4a70de43 || IsDlcClass(classId)))
    LocObjectCreated(classId, objId, obj);
  if (!obj && !FindClass(classId)) {
    bool seen = false;
    for (int k = 0; k < g_unknownCount; k++) seen |= g_unknown[k] == classId;
    if (!seen && g_unknownCount < 64) {
      g_unknown[g_unknownCount++] = classId;
      Log("CreateObject: unknown class %08x (obj %08x)", classId, objId);
    }
  }
  return obj;
}

const char* ClassName(uint32_t id) {
  ClassDesc* d = FindClass(id);
  return d && d->name ? d->name : "?";
}

// Guess which stack/register values are engine objects and log their class (vtbl slot 5 = GetDesc).
const char* GuessClass(uint32_t v) {
  if (v < 0x10000 || (v & 3)) return nullptr;
  __try {
    uint32_t vt = *(uint32_t*)v;
    if (vt < 0xD00000 || vt > 0xEF0000) return nullptr;
    uint32_t fn = ((uint32_t*)vt)[5];
    if (fn < 0x401000 || fn > 0xD00000) return nullptr;
    auto* d = ((ClassDesc * (__thiscall*)(uint32_t)) fn)(v);
    return d && d->name ? d->name : nullptr;
  } __except (EXCEPTION_EXECUTE_HANDLER) { return nullptr; }
}

// Minidump of the faulting process into unsealed\logs\crash_<time>.dmp (stacks, exe .data, memory referenced from
// stacks/registers). dbghelp is loaded on demand. At most 2 per session (first-chance: the game may handle some).
typedef BOOL(WINAPI* MiniDumpWriteDumpFn)(HANDLE, DWORD, HANDLE, int, const void*, const void*, const void*);
volatile LONG g_dumpCount;
void WriteCrashDump(EXCEPTION_POINTERS* ep) {
  if (InterlockedIncrement(&g_dumpCount) > 2) return;
  static MiniDumpWriteDumpFn write;
  if (!write) {
    HMODULE dbghelp = LoadLibraryA("dbghelp.dll");
    write = dbghelp ? (MiniDumpWriteDumpFn)GetProcAddress(dbghelp, "MiniDumpWriteDump") : nullptr;
  }
  if (!write) {
    Log("  crash dump: dbghelp unavailable");
    return;
  }
  SYSTEMTIME t;
  GetLocalTime(&t);
  char path[MAX_PATH];
  sprintf(path, "%s\\crash_%04d%02d%02d_%02d%02d%02d_%ld.dmp", LogDir(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond,
          g_dumpCount);
  HANDLE f = CreateFileA(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    Log("  crash dump: cannot create %s", path);
    return;
  }
  struct {
    DWORD tid;
    EXCEPTION_POINTERS* ep;
    BOOL client;
  } info = {GetCurrentThreadId(), ep, FALSE};
  // MiniDumpWithDataSegs | WithIndirectlyReferencedMemory | WithUnloadedModules | WithThreadInfo | WithProcessThreadData
  const int type = 0x1 | 0x40 | 0x20 | 0x1000 | 0x100;
  BOOL ok = write(GetCurrentProcess(), GetCurrentProcessId(), f, type, &info, nullptr, nullptr);
  CloseHandle(f);
  Log("  crash dump: %s %s", path, ok ? "written" : "FAILED");
}

LONG Report(EXCEPTION_POINTERS* ep) {
  auto* er = ep->ExceptionRecord;
  if (er->ExceptionCode != EXCEPTION_ACCESS_VIOLATION && er->ExceptionCode != EXCEPTION_INT_DIVIDE_BY_ZERO &&
      er->ExceptionCode != EXCEPTION_ILLEGAL_INSTRUCTION)
    return EXCEPTION_CONTINUE_SEARCH;
  if (InterlockedIncrement(&g_avCount) > 8) return EXCEPTION_CONTINUE_SEARCH;
  auto* c = ep->ContextRecord;
  Log("AV at %08x (%s %08x)  eax=%08x ebx=%08x ecx=%08x edx=%08x esi=%08x edi=%08x ebp=%08x esp=%08x",
      (unsigned)(uintptr_t)er->ExceptionAddress, er->ExceptionInformation[0] ? "write" : "read", (unsigned)er->ExceptionInformation[1],
      c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp, c->Esp);
  auto* sp = (uint32_t*)c->Esp;
  // Dwords readable above esp (the faulting thread's own stack: TEB StackBase at fs:[4]).
  const int avail = (int)(((uint32_t)__readfsdword(4) - c->Esp) / 4);
  if (avail < 64) {
    WriteCrashDump(ep);
    return EXCEPTION_CONTINUE_SEARCH;
  }  // foreign/odd stack: dump only
  if ((uintptr_t)er->ExceptionAddress == 0x4da414) {  // mesh instance record fill: dump the compiled-mesh header
    __try {
      auto* q = (uint32_t*)(c->Esi - 0x10);
      Log("  MESHFILL cm hdr %p: %08x %08x %08x %08x | %08x %08x %08x %08x | arr {%08x %08x}", q, q[0], q[1], q[2], q[3], q[4], q[5], q[6],
          q[7], ((uint32_t*)c->Edi)[0], ((uint32_t*)c->Edi)[1]);
      uint32_t* mesh = nullptr;
      for (int i = 0; i < 64; i++)
        if (GuessClass(sp[i]) && !strcmp(GuessClass(sp[i]), "Mesh")) {
          mesh = (uint32_t*)sp[i];
          break;
        }
      if (mesh) {
        Log("  MESHFILL mesh %p:", mesh);
        for (int i = 0; i < 15; i += 5) Log("    %08x %08x %08x %08x %08x", mesh[i], mesh[i + 1], mesh[i + 2], mesh[i + 3], mesh[i + 4]);
        auto* cm = (uint32_t*)mesh[0x38 / 4];
        if (cm) {
          Log("  MESHFILL cm obj %p: %08x %08x %08x %08x %08x %08x", cm, cm[0], cm[1], cm[2], cm[3], cm[4], cm[5]);
          auto* d = (uint32_t*)cm[1];
          Log("  MESHFILL cm data %p: %08x %08x %08x %08x %08x %08x %08x %08x", d, d[0], d[1], d[2], d[3], d[4], d[5], d[6], d[7]);
        }
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) { Log("  MESHFILL dump failed"); }
  }
  LogAddressSpace("  at the crash");
  for (int i = 0; i < 24; i += 8)
    Log("  stack+%02x: %08x %08x %08x %08x %08x %08x %08x %08x", i * 4, sp[i], sp[i + 1], sp[i + 2], sp[i + 3], sp[i + 4], sp[i + 5],
        sp[i + 6], sp[i + 7]);
  {
    char buf[512] = "";
    int n = 0, k = 0;
    Section text = ExeSection(".text");
    for (int i = 0; i < 256 && i < avail && k < 24; i++) {
      uint32_t v = sp[i];
      if (v >= text.start && v < text.end) {
        n += sprintf(buf + n, " %x", v);
        k++;
      }
    }
    Log("  code addrs on stack:%s", buf);
  }
  {
    uint32_t cand[] = {c->Eax, c->Ebx, c->Ecx, c->Edx, c->Esi, c->Edi, c->Ebp};
    for (uint32_t v : cand)
      if (const char* n = GuessClass(v)) Log("  reg object %08x = %s", v, n);
    for (int i = 0; i < 64; i++)
      if (const char* n = GuessClass(sp[i])) Log("  stack[%d] object %08x = %s", i, sp[i], n);
  }
  static const int kIdx[] = {0, 4, 5, 6};
  for (int k : kIdx) {
    uint32_t v = sp[k];
    __try {
      if (v > 0x10000) {
        auto* q = (uint32_t*)v;
        Log("  mem sp[%d]=%08x: %08x %08x %08x %08x %08x %08x %08x %08x", k, v, q[0], q[1], q[2], q[3], q[4], q[5], q[6], q[7]);
      }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
  }
  LONG p = g_ringPos;
  for (int k = 0; k < kRing; k++) {
    Rec& r = g_ring[(p - k + kRing * 4) % kRing];
    if (r.classId) Log("  recent create: %08x %-28s obj %08x -> %p", r.classId, ClassName(r.classId), r.objId, r.obj);
  }
  WriteCrashDump(ep);
  return EXCEPTION_CONTINUE_SEARCH;
}

// The report reads through whatever the registers hold (GuessClass). Those faults are caught where they happen, but this
// handler sees them first: without the check it would report itself and the dump would show the logger, not the crash.
LONG CALLBACK Veh(EXCEPTION_POINTERS* ep) {
  static volatile DWORD reporting;  // thread id
  const DWORD me = GetCurrentThreadId();
  if (reporting == me) return EXCEPTION_CONTINUE_SEARCH;
  const DWORD before = reporting;
  reporting = me;
  LogCrash(true);
  const LONG rc = Report(ep);
  LogCrash(false);
  reporting = before;
  return rc;
}

// Object extent trace (env UNSEALED_OBJTRACE = output path). For every ReadObject call,
// 20-byte records: u8 depth, u8 thread tag, u8 fn (0 ReadObject, 1 variant), u8 0,
// u32 objId, u32 classId, u32 pos0, u32 pos1 (payload positions before/after, SerPos).
// Compared with convert.py's out/pc/extents.jsonl by tools/research/pcobjcmp.py.
FILE* g_objTrace;
CRITICAL_SECTION g_traceCs;
thread_local int t_depth;

typedef void(__thiscall* ReadObjectFn)(Serializer*, void**);
ReadObjectFn g_readTramp[2];

#pragma pack(push, 1)
struct ExtRec {
  uint8_t depth, tid, fn, pad;
  uint32_t objId, classId, pos0, pos1;
};
#pragma pack(pop)

// Heap bin check (arena struct at 0xF981BC, bin heads at +0x12C): a head < 0x10000 means the heap was clobbered.
bool g_heapBad;
void HeapCheck(const ExtRec& r) {
  if (g_heapBad) return;
  auto* bins = (uint32_t*)(0xF981BC + 0x12C);
  static uint32_t base[64];
  static bool have;
  if (!have) {
    memcpy(base, bins, sizeof base);
    have = true;
    return;
  }
  for (int i = 0; i < 64; i++)
    if (bins[i] && bins[i] < 0x10000 && bins[i] != base[i]) {
      g_heapBad = true;
      Log("HEAP CORRUPT after object %08x class %08x (depth %u): bin[%d] = %08x", r.objId, r.classId, r.depth, i, bins[i]);
      return;
    }
}

void TracedRead(int fn, Serializer* s, void** out) {
  ExtRec r{(uint8_t)t_depth, (uint8_t)GetCurrentThreadId(), (uint8_t)fn, 0, 0, 0, SerPos(s), 0};
  if (s->end - s->cur < 8 && s->left) ((void(__thiscall*)(Serializer*))E.Refill)(s);
  if (s->end - s->cur >= 8) {
    r.objId = ((uint32_t*)s->cur)[0];
    r.classId = ((uint32_t*)s->cur)[1];
  }
  t_depth++;
  g_readTramp[fn](s, out);
  t_depth--;
  r.pos1 = SerPos(s);
  HeapCheck(r);
  EnterCriticalSection(&g_traceCs);
  fwrite(&r, sizeof r, 1, g_objTrace);
  if (t_depth == 0) fflush(g_objTrace);
  LeaveCriticalSection(&g_traceCs);
}

void __fastcall ReadObjectHook(Serializer* s, void*, void** out) { TracedRead(0, s, out); }
void __fastcall ReadObjectVariantHook(Serializer* s, void*, void** out) { TracedRead(1, s, out); }

typedef uint32_t(__thiscall* OpenForgeFn)(void*, const char*, uint32_t, uint32_t, uint32_t*, uint32_t, uint32_t);
OpenForgeFn g_openForgeTramp;

uint32_t __fastcall OpenForgeHook(void* mgr, void*, const char* name, uint32_t a, uint32_t b, uint32_t* handle, uint32_t c, uint32_t d) {
  Log("OpenForge(%s, %u, %u, -, %u, %u) ...", name, a & 0xff, b & 0xff, c, d);
  uint32_t r = g_openForgeTramp(mgr, name, a, b, handle, c, d);
  Log("OpenForge(%s) -> %u handle %08x", name, r & 0xff, handle ? *handle : 0);
  return r;
}

}  // namespace

// Test only: UNSEALED_TEST_DOCS=<dir> stands in for the Documents folder, so test runs never touch the real saves.
typedef HRESULT(WINAPI* FolderWFn)(HWND, int, HANDLE, DWORD, LPWSTR);
typedef HRESULT(WINAPI* FolderAFn)(HWND, int, HANDLE, DWORD, LPSTR);
FolderWFn g_folderW;
FolderAFn g_folderA;
wchar_t g_docsW[MAX_PATH];
char g_docsA[MAX_PATH];
HRESULT WINAPI FolderWHook(HWND w, int id, HANDLE t, DWORD f, LPWSTR out) {
  if ((id & 0xff) != 5) return g_folderW(w, id, t, f, out);  // CSIDL_PERSONAL
  wcscpy(out, g_docsW);
  Log("test: Documents -> %s", g_docsA);
  return S_OK;
}
HRESULT WINAPI FolderAHook(HWND w, int id, HANDLE t, DWORD f, LPSTR out) {
  if ((id & 0xff) != 5) return g_folderA(w, id, t, f, out);
  strcpy(out, g_docsA);
  Log("test: Documents -> %s", g_docsA);
  return S_OK;
}
void InstallTestDocs() {
  uint32_t n = GetEnvironmentVariableA("UNSEALED_TEST_DOCS", g_docsA, sizeof g_docsA);
  if (!n) return;
  bool ok = n < sizeof g_docsA && GetEnvironmentVariableW(L"UNSEALED_TEST_DOCS", g_docsW, MAX_PATH) &&
            GetFileAttributesW(g_docsW) != INVALID_FILE_ATTRIBUTES &&
            (g_folderW = (FolderWFn)HookIat("SHELL32.dll", "SHGetFolderPathW", (void*)&FolderWHook, nullptr)) &&
            (g_folderA = (FolderAFn)HookIat("SHELL32.dll", "SHGetFolderPathA", (void*)&FolderAHook, nullptr));
  if (ok) return;
  Log("test: UNSEALED_TEST_DOCS could not be applied, stopping so that the real saves are not touched");
  ExitProcess(3);
}

// Test only: UNSEALED_TEST_PROFILE=<name> stands in for the registry key with the player's profile (options, unlock codes, finished game), which the
// Documents folder does not hold: HKCU\Software\pop-unsealed-test\<name>. A name that does not exist yet is a player who never played.
typedef LSTATUS(WINAPI* OpenKeyFn)(HKEY, LPCSTR, DWORD, REGSAM, PHKEY);
typedef LSTATUS(WINAPI* CreateKeyFn)(HKEY, LPCSTR, DWORD, LPSTR, DWORD, REGSAM, const LPSECURITY_ATTRIBUTES, PHKEY, LPDWORD);
OpenKeyFn g_openKey;
CreateKeyFn g_createKey;
char g_profile[128];
LPCSTR ProfileKey(LPCSTR sub) {
  if (!sub || !strstr(sub, "Prince of Persia\\1.0\\Game")) return sub;
  Log("test: profile -> %s", g_profile);
  return g_profile;
}
LSTATUS WINAPI OpenKeyHook(HKEY k, LPCSTR sub, DWORD o, REGSAM s, PHKEY out) { return g_openKey(k, ProfileKey(sub), o, s, out); }
LSTATUS WINAPI CreateKeyHook(HKEY k, LPCSTR sub, DWORD r, LPSTR c, DWORD o, REGSAM s, const LPSECURITY_ATTRIBUTES a, PHKEY out, LPDWORD d) {
  return g_createKey(k, ProfileKey(sub), r, c, o, s, a, out, d);
}
void InstallTestProfile() {
  char name[64];
  uint32_t n = GetEnvironmentVariableA("UNSEALED_TEST_PROFILE", name, sizeof name);
  if (!n) return;
  if (n < sizeof name) {
    wsprintfA(g_profile, "Software\\pop-unsealed-test\\%s", name);
    g_openKey = (OpenKeyFn)HookIat("ADVAPI32.dll", "RegOpenKeyExA", (void*)&OpenKeyHook, nullptr);
    g_createKey = (CreateKeyFn)HookIat("ADVAPI32.dll", "RegCreateKeyExA", (void*)&CreateKeyHook, nullptr);
  }
  if (g_openKey && g_createKey) return;
  Log("test: UNSEALED_TEST_PROFILE could not be applied, stopping so that the real profile is not touched");
  ExitProcess(3);
}

void InstallDiag() {
  InstallTestDocs();
  InstallTestProfile();
  static const uint8_t kCreateProlog[] = {0x51, 0x8B, 0x54, 0x24, 0x08, 0x53};
  g_createTramp = (CreateObjectFn)Detour(E.CreateObject, (void*)&CreateObjectHook, 6, kCreateProlog);
  AddVectoredExceptionHandler(0, Veh);
  if (getenv("UNSEALED_TEST_CRASH")) {  // test hook for the crash log + dump: AV on a worker thread after N ms
    static DWORD ms = atoi(getenv("UNSEALED_TEST_CRASH"));
    CreateThread(
        nullptr, 0,
        [](void*) -> DWORD {
          Sleep(ms);
          *(volatile int*)0 = 1;
          return 0;
        },
        nullptr, 0, nullptr);
  }
  static const uint8_t kOpenProlog[] = {0x83, 0xEC, 0x0C, 0x53, 0x55};
  g_openForgeTramp = (OpenForgeFn)Detour(Sym("OpenForge"), (void*)&OpenForgeHook, 5, kOpenProlog);
  if (const char* path = getenv("UNSEALED_OBJTRACE")) {
    InitializeCriticalSection(&g_traceCs);
    g_objTrace = fopen(path, "wb");
    static const uint8_t kReadProlog[] = {0x83, 0xEC, 0x08, 0x53, 0x56};
    if (g_objTrace) {
      g_readTramp[0] = (ReadObjectFn)Detour(E.ReadObject, (void*)&ReadObjectHook, 5, kReadProlog);
      g_readTramp[1] = (ReadObjectFn)Detour(Sym("ReadObjectVariant"), (void*)&ReadObjectVariantHook, 5, kReadProlog);
    }
    Log("object trace -> %s (%s)", path, g_objTrace && g_readTramp[0] && g_readTramp[1] ? "ok" : "FAILED");
  }
  Log("diag installed (CreateObject hook %s)", g_createTramp ? "ok" : "FAILED");
}

void LogAddressSpace(const char* tag) {
  size_t total = 0, largest = 0;
  MEMORY_BASIC_INFORMATION m;
  for (uintptr_t a = 0x10000; a < 0x80000000 && VirtualQuery((void*)a, &m, sizeof m); a = (uintptr_t)m.BaseAddress + m.RegionSize)
    if (m.State == MEM_FREE) {
      total += m.RegionSize;
      if (m.RegionSize > largest) largest = m.RegionSize;
    }
  Log("%s: address space free %u MB, largest block %u MB", tag, (unsigned)(total >> 20), (unsigned)(largest >> 20));
}
