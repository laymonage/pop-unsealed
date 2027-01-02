// The game's lookup of shaders, extended, and Direct3D's compiler for shaders of our own.
//
// The game never compiles shaders: it looks a 64-bit permutation key up in its shader cache (EKShadersPCCompress.bin) and draws nothing / black when
// the key is absent. The hook here is asked then. In this order it takes what a FindShaderFn has ready, a shader given to AddShader, or what a
// BuildShaderFn compiles. The Epilogue's shaders come in through SetShaderSource (dlc/shaders.cpp). Layout of a blob: tools/shaders.py.
#include "core/shadercache.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <cfloat>
#include <cstring>
#include <map>
#include <set>

namespace {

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
int g_missing;
bool g_frameJobs;  // logged
// EKFramejobBlend to EKFramejobDynamicAO: asked for at the start, but their sources in the cache have render states and no code.
constexpr uint64_t kFrameJobFirst = 0x1a, kFrameJobLast = 0x27;
FindShaderFn g_find;
BuildShaderFn g_build;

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

// A blob for a shader of our own that reads only the picture (sampler PointSamplingSampler of g_Texture) and sets no states.
std::vector<uint8_t> BuildOwn(const char* source) {
  auto ps = CompileShader(source, {}, "PSMain", "ps_3_0"), vs = CompileShader(source, {}, "VSMain", "vs_3_0");
  if (ps.empty() || vs.empty()) return {};
  static const char kSampler[] =
      "PointSamplingSampler\0g_Texture\0\0\0\0\0\0\0\0\0\x33\x01\x11\x01\0\0\0";  // register 0, no border, point filter, clamped
  uint8_t head[48] = {0xEF, 0xBE, 0, 0, 1};
  uint32_t sizes[2] = {(uint32_t)vs.size() * 4, (uint32_t)ps.size() * 4},
           tail[4] = {ScanShader(vs, nullptr) + 1, ScanShader(ps, nullptr), 1, 0};
  uint64_t hashes[2] = {HashShader(vs), HashShader(ps)};
  memcpy(head + 8, sizes, 8), memcpy(head + 16, hashes, 16), memcpy(head + 32, tail, 16);
  std::vector<uint8_t> out(head, head + 48);
  out.insert(out.end(), (uint8_t*)vs.data(), (uint8_t*)(vs.data() + vs.size()));
  out.insert(out.end(), (uint8_t*)ps.data(), (uint8_t*)(ps.data() + ps.size()));
  out.insert(out.end(), kSampler, kSampler + sizeof kSampler);
  return out;
}

// 0x4E6E70: finds the key in the game's cache, reads the blob and registers it; false when the cache lacks the key.
bool __fastcall LoadHook(void* db, void*, uint32_t lo, uint32_t hi) {
  if (g_load(db, lo, hi)) return true;
  uint64_t id = (uint64_t)hi << 32 | lo;
  const uint8_t* blob = nullptr;
  AcquireSRWLockExclusive(&g_lock);
  if (g_find) blob = g_find(lo, hi);
  if (!blob) {
    if (g_seen.insert(id).second) {
      uint32_t t = GetTickCount();
      auto own = g_own.find(id);
      auto b = own != g_own.end() ? BuildOwn(own->second) : g_build ? g_build(lo, hi) : std::vector<uint8_t>();
      if (!b.empty()) {
        Log("shaders: %08x%08x compiled, %u ms", hi, lo, GetTickCount() - t);
        g_built[id] = std::move(b);
      } else if (id < kFrameJobFirst || id > kFrameJobLast) {
        Log("shaders: %08x%08x MISSING (%d)", hi, lo, ++g_missing);
      } else if (!g_frameJobs) {
        g_frameJobs = true;
        Log("shaders: the frame job shaders (1a to 27) have no code, as in the original game");
      }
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

}  // namespace

bool FindShaderCompiler() {
  HMODULE dll = GetModuleHandleA("d3dx9_39.dll");
  if (dll && !g_compile) g_compile = (CompileFn)GetProcAddress(dll, "D3DXCompileShader");
  return g_compile != nullptr;
}

std::vector<uint32_t> CompileShader(const std::string& src, const ShaderMacros& macros, const char* entry, const char* profile) {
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

uint32_t ScanShader(const std::vector<uint32_t>& w, ShaderMacros* inputs) {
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

uint64_t HashShader(const std::vector<uint32_t>& code) {
  uint64_t h = 0xcbf29ce484222325ull;
  for (uint32_t w : code) h = (h ^ w) * 0x100000001b3ull;
  return h;
}

bool HookShaderLookup() {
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

void SetShaderSource(FindShaderFn find, BuildShaderFn build) {
  g_find = find;
  g_build = build;
}

bool AddShader(uint32_t key, const char* source) {
  if (!HookShaderLookup() || !FindShaderCompiler()) return false;
  g_own[key] = source;
  return true;
}
