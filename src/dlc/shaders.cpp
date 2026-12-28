// Shaders of the Epilogue's materials.
//
// The game never compiles shaders: it looks a 64-bit permutation key up in its shader cache (EKShadersPCCompress.bin) and
// draws nothing / black when the key is absent. On the 360 the DLC brings a second cache (ekshadersxenoncompress_dlc.bin)
// that the title update loads; the PC cache has only 16 of its 122 keys, and none of the depth pre-pass variants that only
// the PC renderer asks for. tools/shaders.py compiles the missing permutations from the HLSL source the caches contain and
// writes EKShadersPC_dlc.bin, which this file serves whenever the game's own lookup fails.
// Base-game materials can also meet a light setup in the Epilogue that the PC cache has no shader for, so a key that is in
// neither cache is compiled here on first use (~30 ms), with the same source, macros, compiler and blob layout.
//
// Pack: "RPSH", u32 version (2), u32 count, u32 offset of the compiler data, count * {u32 keyLo, u32 keyHi, u32 offset, u32 size}
// sorted by (keyHi, keyLo), then the blobs in the format of the game's cache entries (layout: tools/shaders.py), then the
// compiler data: str = u32 length + bytes; u32 families * {u32 id, str source, u32 n * {str variable, u32 bits},
// u32 n * {u32 state class, u32 constant states, u32 named states, str constants, str names},
// u32 n * {str sampler name, str record before the register, str record after it}}.
#include "dlc/shaders.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cfloat>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace {

struct PackEntry {
  uint32_t lo, hi, offset, size;
};

const uint8_t* g_pack;
uint32_t g_packSize, g_count;
const PackEntry* g_entries;

typedef bool(__thiscall* LoadFn)(void* db, uint32_t lo, uint32_t hi);
typedef void(__thiscall* AddBlobFn)(void* mgr, const uint32_t* key, const uint8_t* blob);
typedef void(__thiscall* MapCommitFn)(void* map, int flag);
LoadFn g_load;
AddBlobFn g_addBlob;
MapCommitFn g_commit;
void** g_shaderMgr;

SRWLOCK g_lock = SRWLOCK_INIT;
std::set<uint64_t> g_seen;                         // keys already logged
std::map<uint64_t, std::vector<uint8_t>> g_built;  // compiled here (the engine may keep pointers into a blob)
std::map<uint64_t, const char*> g_own;             // AddShader
int g_served, g_missing;

// ---- compiling a permutation ---------------------------------------------------------------------------------------
struct Var {
  std::string name;
  uint32_t bits;
};
struct States {
  uint32_t nconst, nnames;
  std::string consts, names;
};
struct Sampler {
  std::string head, tail;
};
struct Family {
  std::string source;
  std::vector<Var> vars;
  std::map<uint32_t, States> states;  // by StateClass()
  std::map<std::string, Sampler> samplers;
};
std::map<uint32_t, Family> g_families;

struct Buffer {  // ID3DXBuffer
  virtual long __stdcall QueryInterface(const void*, void**) = 0;
  virtual unsigned long __stdcall AddRef() = 0;
  virtual unsigned long __stdcall Release() = 0;
  virtual void* __stdcall GetBufferPointer() = 0;
  virtual DWORD __stdcall GetBufferSize() = 0;
};
struct Macro {
  const char *name, *value;
};
typedef long(WINAPI* CompileFn)(const char* src, UINT len, const Macro*, void* include, const char* entry, const char* profile, DWORD flags,
                                Buffer** code, Buffer** messages, void** constants);
CompileFn g_compile;

struct Reader {
  const uint8_t *p, *end;
  bool ok = true;
  uint32_t U32() {
    if (end - p < 4) {
      ok = false;
      return 0;
    }
    uint32_t v;
    memcpy(&v, p, 4), p += 4;
    return v;
  }
  std::string Str() {
    uint32_t n = U32();
    if (!ok || (uint32_t)(end - p) < n) {
      ok = false;
      return {};
    }
    p += n;
    return std::string((const char*)p - n, n);
  }
};

bool FindCompiler() {
  HMODULE dll = GetModuleHandleA("d3dx9_39.dll");
  if (dll) g_compile = (CompileFn)GetProcAddress(dll, "D3DXCompileShader");
  return g_compile != nullptr;
}

bool ReadCompilerData(const uint8_t* p, const uint8_t* end) {
  Reader r{p, end};
  for (uint32_t nf = r.U32(); nf-- && r.ok;) {
    Family& f = g_families[r.U32()];
    f.source = r.Str();
    for (uint32_t n = r.U32(); n-- && r.ok;) {
      Var v;
      v.name = r.Str();
      v.bits = r.U32();
      f.vars.push_back(v);
    }
    for (uint32_t n = r.U32(); n-- && r.ok;) {
      States& s = f.states[r.U32()];
      s.nconst = r.U32(), s.nnames = r.U32(), s.consts = r.Str(), s.names = r.Str();
    }
    for (uint32_t n = r.U32(); n-- && r.ok;) {
      Sampler& s = f.samplers[r.Str()];
      s.head = r.Str();
      s.tail = r.Str();
    }
  }
  if (!r.ok) g_families.clear();
  return r.ok && FindCompiler();
}

typedef std::vector<std::pair<std::string, std::string>> Macros;

std::vector<uint32_t> Compile(const std::string& src, const Macros& macros, const char* entry, const char* profile) {
  std::vector<Macro> m;
  for (auto& d : macros) m.push_back({d.first.c_str(), d.second.c_str()});
  m.push_back({nullptr, nullptr});
  // The shipped shaders were built with truncating x87 arithmetic; a depth pre-pass and its colour pass must agree.
  unsigned cw, old;
  _controlfp_s(&old, 0, 0);
  _controlfp_s(&cw, _PC_53 | _RC_CHOP, _MCW_PC | _MCW_RC);
  Buffer *code = nullptr, *msg = nullptr;
  g_compile(src.data(), (UINT)src.size(), m.data(), nullptr, entry, profile, 0x1008 /* compatibility, row-major */, &code, &msg, nullptr);
  _controlfp_s(&cw, old, _MCW_PC | _MCW_RC);
  std::vector<uint32_t> out;
  if (code) {
    auto* w = (const uint32_t*)code->GetBufferPointer();
    out.assign(w, w + code->GetBufferSize() / 4);
    code->Release();
  } else if (msg) {
    Log("shaders: %s: %.300s", entry, (const char*)msg->GetBufferPointer());
  }
  if (msg) msg->Release();
  return out;
}

// Instructions of a shader without declarations and definitions; `inputs` receives VTXOUT_<semantic><n> of its inputs.
uint32_t Scan(const std::vector<uint32_t>& w, Macros* inputs) {
  uint32_t count = 0;
  for (size_t i = 1; i < w.size() && w[i] != 0xFFFF;) {
    uint32_t op = w[i] & 0xFFFF;
    if (op == 0xFFFE) {
      i += 1 + ((w[i] >> 16) & 0x7FFF);
      continue;
    }
    if (op == 0x1F && inputs && i + 2 < w.size() && (((w[i + 2] >> 28) & 7) | ((w[i + 2] >> 8) & 0x18)) == 1) {
      uint32_t usage = w[i + 1] & 0x1F;
      char name[32];
      wsprintfA(name, "VTXOUT_%s%u", usage == 10 ? "COLOR" : "TEXCOORD", (w[i + 1] >> 16) & 0xF);
      inputs->push_back({name, "1"});
    }
    if (op != 0x1F && op != 0x51 && op != 0x30 && op != 0x2F) count++;
    i += 1 + ((w[i] >> 24) & 0xF);
  }
  return count;
}

uint64_t Hash(const std::vector<uint32_t>& code) {  // identity of the code for the engine's shader maps
  uint64_t h = 0xcbf29ce484222325ull;
  for (uint32_t w : code) h = (h ^ w) * 0x100000001b3ull;
  return h;
}

// A blob for a shader of our own that reads only the picture (sampler PointSamplingSampler of g_Texture) and sets no states.
std::vector<uint8_t> BuildOwn(const char* source) {
  auto ps = Compile(source, {}, "PSMain", "ps_3_0"), vs = Compile(source, {}, "VSMain", "vs_3_0");
  if (ps.empty() || vs.empty()) return {};
  static const char kSampler[] =
      "PointSamplingSampler\0g_Texture\0\0\0\0\0\0\0\0\0\x33\x01\x11\x01\0\0\0";  // register 0, no border, point filter, clamped
  uint8_t head[48] = {0xEF, 0xBE, 0, 0, 1};
  uint32_t sizes[2] = {(uint32_t)vs.size() * 4, (uint32_t)ps.size() * 4}, tail[4] = {Scan(vs, nullptr) + 1, Scan(ps, nullptr), 1, 0};
  uint64_t hashes[2] = {Hash(vs), Hash(ps)};
  memcpy(head + 8, sizes, 8), memcpy(head + 16, hashes, 16), memcpy(head + 32, tail, 16);
  std::vector<uint8_t> out(head, head + 48);
  out.insert(out.end(), (uint8_t*)vs.data(), (uint8_t*)(vs.data() + vs.size()));
  out.insert(out.end(), (uint8_t*)ps.data(), (uint8_t*)(ps.data() + ps.size()));
  out.insert(out.end(), kSampler, kSampler + sizeof kSampler);
  return out;
}

// The cache blob for a key, or empty when the family is unknown or the shader does not compile.
std::vector<uint8_t> BuildBlob(uint32_t lo, uint32_t hi) {
  auto fam = g_families.find(lo & 0xFF);
  if (!g_compile || fam == g_families.end()) return {};
  const Family& f = fam->second;
  uint64_t key = (uint64_t)hi << 32 | lo;
  Macros macros{{"PC", "1"}};
  uint32_t pos = 8, cls = 0;
  static const char* const kStateVars[] = {"SHADOWMAP", "DEPTHOUT", "NEEDDEPTH", "OUTLINE", "SKYBLEND"};
  for (const Var& v : f.vars) {
    uint32_t value = (uint32_t)(key >> pos) & ((1u << v.bits) - 1);
    pos += v.bits;
    if (!value) continue;
    macros.push_back({v.name, std::to_string(value)});
    for (int i = 0; i < 5; i++)
      if (v.name == kStateVars[i]) cls |= 1u << i;
  }
  auto st = f.states.find(cls);
  if (st == f.states.end()) return {};
  auto ps = Compile(f.source, macros, "PSMain", "ps_3_0");
  if (ps.empty()) return {};
  uint32_t psCount = Scan(ps, &macros);
  auto vs = Compile(f.source, macros, "VSMain", "vs_3_0");
  if (vs.empty()) return {};

  std::vector<uint8_t> out(48);
  auto add = [&](const void* p, size_t n) { out.insert(out.end(), (const uint8_t*)p, (const uint8_t*)p + n); };
  add(vs.data(), vs.size() * 4);
  add(ps.data(), ps.size() * 4);
  add(st->second.consts.data(), st->second.consts.size());
  uint32_t nsamplers = 0, flags = 0;
  auto* table = (const uint8_t*)(ps.data() + 3);  // D3DXSHADER_CONSTANTTABLE after the version, comment and "CTAB" words
  auto* t = (const uint32_t*)table;
  for (uint32_t i = 0; i < t[3]; i++) {
    auto* c = (const uint32_t*)(table + t[4] + 20 * i);  // name offset, u16 register set, u16 register index, ..
    if ((c[1] & 0xFFFF) != 3) continue;
    std::string name = (const char*)table + c[0];
    auto s = f.samplers.find(name);
    if (s == f.samplers.end()) {
      Log("shaders: unknown sampler %s", name.c_str());
      return {};
    }
    uint32_t reg = c[1] >> 16;
    add(s->second.head.data(), s->second.head.size());
    add(&reg, 4);
    add(s->second.tail.data(), s->second.tail.size());
    nsamplers++;
    if (name == "ShadowSampler") flags |= 4;
    if (name == "g_DepthBufferSampler") flags |= 1;
  }
  add(st->second.names.data(), st->second.names.size());
  uint8_t head[48] = {0xEF, 0xBE, (uint8_t)st->second.nconst, (uint8_t)st->second.nnames, (uint8_t)nsamplers};
  uint32_t sizes[2] = {(uint32_t)vs.size() * 4, (uint32_t)ps.size() * 4};
  uint64_t hashes[2] = {Hash(vs), Hash(ps)};
  uint32_t tail[4] = {Scan(vs, nullptr) + 1, psCount, flags, 0};
  memcpy(head + 8, sizes, 8), memcpy(head + 16, hashes, 16), memcpy(head + 32, tail, 16);
  memcpy(out.data(), head, 48);
  return out;
}

void OpenPack() {
  if (GetEnvironmentVariableA("UNSEALED_TEST_NOSHADERS", nullptr, 0)) {
    Log("test: shader pack not loaded");
    return;
  }
  char path[MAX_PATH];
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  char* slash = strrchr(path, '\\');
  lstrcpyA(slash ? slash + 1 : path, "EKShadersPC_dlc.bin");
  HANDLE f = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) {
    Log("shaders: %s not found, the Epilogue's materials will be black or missing", path);
    return;
  }
  uint32_t size = GetFileSize(f, nullptr);
  HANDLE m = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
  auto* p = m ? (const uint8_t*)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0) : nullptr;  // stays mapped
  if (m) CloseHandle(m);
  CloseHandle(f);
  auto* h = (const uint32_t*)p;
  if (!p || size < 16 || memcmp(p, "RPSH", 4) || h[1] != 2 || h[2] > (size - 16) / sizeof(PackEntry) || h[3] > size) {
    Log("shaders: %s is not a valid shader pack", path);
    return;
  }
  auto* e = (const PackEntry*)(p + 16);
  for (uint32_t i = 0; i < h[2]; i++)
    if (e[i].offset > size || e[i].size > size - e[i].offset) {
      Log("shaders: %s is truncated", path);
      return;
    }
  g_pack = p, g_packSize = size, g_count = h[2], g_entries = e;
  bool ok = ReadCompilerData(p + h[3], p + size);
  Log("shaders: %u extra shaders, compiler %s", g_count, ok ? "ready" : "not available");
}

const PackEntry* Find(uint32_t lo, uint32_t hi) {
  uint64_t key = (uint64_t)hi << 32 | lo;
  uint32_t a = 0, b = g_count;
  while (a < b) {
    uint32_t m = (a + b) / 2;
    uint64_t k = (uint64_t)g_entries[m].hi << 32 | g_entries[m].lo;
    if (k == key) return &g_entries[m];
    if (k < key) a = m + 1;
    else b = m;
  }
  return nullptr;
}

// Test only (UNSEALED_TEST_SHADERCOMPILE=N): build every N-th pack entry here and compare it with the pack, hashes aside.
void SelfTest() {
  char v[16] = "";
  if (!GetEnvironmentVariableA("UNSEALED_TEST_SHADERCOMPILE", v, sizeof v)) return;
  uint32_t step = atoi(v) > 0 ? atoi(v) : 100, same = 0, total = 0, t0 = GetTickCount();
  for (uint32_t i = 0; i < g_count; i += step, total++) {
    auto b = BuildBlob(g_entries[i].lo, g_entries[i].hi);
    const uint8_t* p = g_pack + g_entries[i].offset;
    if (b.size() == g_entries[i].size && !memcmp(b.data(), p, 16) && !memcmp(b.data() + 32, p + 32, b.size() - 32)) same++;
    else Log("test: shader %08x%08x differs from the pack", g_entries[i].hi, g_entries[i].lo);
  }
  Log("test: shaders: %u of %u compiled here equal the pack, %u ms", same, total, GetTickCount() - t0);
}

// 0x4E6E70: finds the key in the game's cache, reads the blob and registers it; false when the cache lacks the key.
bool __fastcall LoadHook(void* db, void*, uint32_t lo, uint32_t hi) {
  if (g_load(db, lo, hi)) return true;
  uint64_t id = (uint64_t)hi << 32 | lo;
  const uint8_t* blob = nullptr;
  AcquireSRWLockExclusive(&g_lock);
  if (const PackEntry* e = Find(lo, hi)) {
    blob = g_pack + e->offset;
    if (g_seen.insert(id).second) Log("shaders: %08x%08x from the DLC pack (%d)", hi, lo, ++g_served);
  } else {
    if (g_seen.insert(id).second) {
      uint32_t t = GetTickCount();
      auto own = g_own.find(id);
      auto b = own != g_own.end() ? BuildOwn(own->second) : BuildBlob(lo, hi);
      if (b.empty()) Log("shaders: %08x%08x MISSING (%d)", hi, lo, ++g_missing);
      else Log("shaders: %08x%08x compiled, %u ms", hi, lo, GetTickCount() - t), g_built[id] = std::move(b);
    }
    auto it = g_built.find(id);
    if (it != g_built.end()) blob = it->second.data();
  }
  ReleaseSRWLockExclusive(&g_lock);
  if (!blob) return false;
  uint32_t key[2] = {lo, hi};
  g_addBlob(*g_shaderMgr, key, blob);
  g_commit((uint8_t*)*g_shaderMgr + 0x2C, 1);  // as the original does after registering
  return true;
}

bool HookLookup() {
  if (g_load) return true;
  uintptr_t load = Sym("ShaderDb_Load");
  g_addBlob = (AddBlobFn)Sym("ShaderMgr_AddBlob");
  g_commit = (MapCommitFn)Sym("ShaderMap_Commit");
  if (!load || !g_addBlob || !g_commit || !Sym("g_ShaderMgrPtr")) {
    Log("shaders: symbols not resolved");
    return false;
  }
  g_shaderMgr = (void**)Sym("g_ShaderMgrPtr");
  static const uint8_t kExpect[10] = {0x53, 0x55, 0x8B, 0xE9, 0x8B, 0x8D, 0x70, 0x07, 0x00, 0x00};
  g_load = (LoadFn)Detour(load, (void*)&LoadHook, sizeof kExpect, kExpect);
  if (!g_load) Log("shaders: hook FAILED");
  return g_load != nullptr;
}

}  // namespace

bool AddShader(uint32_t key, const char* source) {
  if (!HookLookup() || !FindCompiler()) return false;
  g_own[key] = source;
  return true;
}

void InstallShaderHooks() {
  if (!HookLookup()) return;
  OpenPack();
  SelfTest();
}
