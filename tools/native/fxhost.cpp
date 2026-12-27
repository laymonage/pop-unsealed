// Compiler host for tools/shaders.py: D3DXCompileShader of d3dx9_39.dll (the version the game's shaders were built with) in a
// 32-bit process with the x87 FPU set to truncate, which is how the constants of the shipped shaders were computed.
// stdin, repeated: str source, str entry, str profile, u32 flags, u32 n, n * (str name, str value); str = u32 length + bytes.
// stdout per request: i32 HRESULT, str code, str messages.
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <float.h>
#include <io.h>
#include <string>
#include <vector>

struct Buffer {  // ID3DXBuffer
  virtual long __stdcall QueryInterface(const void*, void**) = 0;
  virtual unsigned long __stdcall AddRef() = 0;
  virtual unsigned long __stdcall Release() = 0;
  virtual void* __stdcall GetBufferPointer() = 0;
  virtual DWORD __stdcall GetBufferSize() = 0;
};
struct Macro { const char *name, *value; };
typedef long(WINAPI* CompileFn)(const char* src, UINT len, const Macro*, void* include, const char* entry, const char* profile,
                                DWORD flags, Buffer** code, Buffer** messages, void** constants);

static void Read(void* p, size_t n) {
  if (n && fread(p, 1, n, stdin) != n) exit(0);  // end of input: the parent is done
}
static unsigned ReadU32() { unsigned v; Read(&v, 4); return v; }
static std::string ReadStr() { std::string s(ReadU32(), 0); Read(&s[0], s.size()); return s; }
static void WriteBuffer(Buffer* b) {
  unsigned n = b ? b->GetBufferSize() : 0;
  fwrite(&n, 4, 1, stdout);
  if (n) fwrite(b->GetBufferPointer(), 1, n, stdout);
  if (b) b->Release();
}

int main() {
  _setmode(_fileno(stdin), _O_BINARY);
  _setmode(_fileno(stdout), _O_BINARY);
  wchar_t file[MAX_PATH];  // UNSEALED_D3DX: a copy of it under another name (setup.py)
  DWORD len = GetEnvironmentVariableW(L"UNSEALED_D3DX", file, MAX_PATH);
  HMODULE dll = len && len < MAX_PATH ? LoadLibraryW(file) : LoadLibraryA("d3dx9_39.dll");
  auto compile = dll ? (CompileFn)GetProcAddress(dll, "D3DXCompileShader") : nullptr;
  if (!compile) { fprintf(stderr, "d3dx9_39.dll not found\n"); return 2; }
  for (;;) {
    std::string src = ReadStr(), entry = ReadStr(), profile = ReadStr();
    unsigned flags = ReadU32(), n = ReadU32();
    std::vector<std::string> text(2 * n);
    for (auto& t : text) t = ReadStr();
    std::vector<Macro> macros;
    for (unsigned i = 0; i < n; i++) macros.push_back({text[2 * i].c_str(), text[2 * i + 1].c_str()});
    macros.push_back({nullptr, nullptr});
    unsigned cw;
    _controlfp_s(&cw, _PC_53 | _RC_CHOP, _MCW_PC | _MCW_RC);
    Buffer *code = nullptr, *messages = nullptr;
    long hr = compile(src.data(), (UINT)src.size(), macros.data(), nullptr, entry.c_str(), profile.c_str(), flags, &code, &messages, nullptr);
    _controlfp_s(&cw, _RC_NEAR, _MCW_RC);
    fwrite(&hr, 4, 1, stdout);
    WriteBuffer(code);
    WriteBuffer(messages);
    fflush(stdout);
  }
}
