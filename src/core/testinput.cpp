// Tests only: UNSEALED_TEST_INPUT=name of a shared memory block with the keys and the mouse. tools/pctest.py makes it and writes into it, so a run can
// press keys while another window is in front, and the real keyboard and mouse do not get into the run.
//
// The game reads keyboard and mouse through DirectInput only (GetDeviceState). It takes the devices for itself while its window has the focus: WM_SETFOCUS
// switches its input on, WM_KILLFOCUS, WM_CANCELMODE and WM_CAPTURECHANGED off (0x4015D0). The menu's mouse pointer follows WM_MOUSEMOVE, if the
// window is in front. So here the devices answer from the memory block and are never really acquired, the window is told once that it has the focus
// and never that it lost it, GetForegroundWindow gives the game's window (that also keeps the game from pausing), and nothing brings the
// window to the front or touches the real mouse pointer. Controllers are left as they are.
//
// The pictures come from Direct3D's back buffer: the window may be covered, and then Windows has nothing but black for it (seen).
#include "core/testinput.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>
#include <d3d9.h>
#include <cstdint>
#include <cstring>
#include <initializer_list>

namespace {

struct Shared {       // the same in tools/pctest.py
  uint8_t keys[256];  // by virtual key, 1 = down
  uint8_t buttons[8];
  int32_t x, y;              // sum of all movements
  volatile LONG want, done;  // number of the picture that is asked for, and of the one in `picture`
  uint32_t picture[540][960];
};
Shared* g_in;
constexpr WPARAM kOurs = 0x5553;  // wParam of the messages that are meant for the game
HWND g_window;

// ---- DirectInput ----
// The entries in the method table itself are replaced: dinput8.dll refuses an object with a copy of its table. All devices of a kind share a
// table, so whatever is no keyboard and no mouse goes on to the method that was there.
struct Device {
  void* self;
  uint8_t type;  // DI8DEVTYPE_MOUSE 0x12, _KEYBOARD 0x13
} g_devices[32];
void* g_first[2];  // the mouse and the keyboard that the game read first: only they answer, the others are at rest
bool g_read;
int g_deviceCount;
uint8_t TypeOf(void* self) {
  for (int i = 0; i < g_deviceCount; i++)
    if (g_devices[i].self == self) return g_devices[i].type;
  return 0;
}
struct Table {
  void** at;
  void* old[32];
} g_tables[4];
template <typename Fn>
Fn Old(void* self, int method) {
  for (Table& t : g_tables)
    if (t.at == *(void***)self) return (Fn)t.old[method];
  return nullptr;
}

template <int method>
HRESULT WINAPI Nothing(void* self) {  // Acquire, Unacquire, Poll
  return TypeOf(self) ? S_OK : Old<HRESULT(WINAPI*)(void*)>(self, method)(self);
}
HRESULT WINAPI SetCooperativeLevel(void* self, HWND wnd, DWORD flags) {
  return TypeOf(self) ? S_OK : Old<HRESULT(WINAPI*)(void*, HWND, DWORD)>(self, 13)(self, wnd, flags);
}
HRESULT WINAPI GetDeviceData(void* self, DWORD size, void* data, DWORD* count, DWORD flags) {
  if (!TypeOf(self)) return Old<HRESULT(WINAPI*)(void*, DWORD, void*, DWORD*, DWORD)>(self, 10)(self, size, data, count, flags);
  static bool logged;
  if (!logged) Log("test input: GetDeviceData is used, it gives nothing");
  logged = true;
  if (count) *count = 0;
  return S_OK;
}
HRESULT WINAPI GetDeviceState(void* self, DWORD size, void* out) {
  uint8_t type = TypeOf(self);
  if (!type) return Old<HRESULT(WINAPI*)(void*, DWORD, void*)>(self, 9)(self, size, out);
  memset(out, 0, size);
  void*& first = g_first[type == 0x13];
  if (!first) {
    first = self;
    Log("test input: the game reads the %s, %lu bytes", type == 0x13 ? "keyboard" : "mouse", size);
  }
  g_read = true;
  if (first != self) return S_OK;
  if (type == 0x13) {
    static uint8_t scan[256];
    if (!scan[VK_SPACE])
      for (int vk = 1; vk < 256; vk++) {
        UINT s = MapVirtualKeyA(vk, MAPVK_VK_TO_VSC);
        bool extended = (vk >= VK_PRIOR && vk <= VK_DELETE) || vk == VK_RCONTROL || vk == VK_RMENU || vk == VK_DIVIDE;
        scan[vk] = (uint8_t)(s & 0x7f ? s | (extended ? 0x80 : 0) : 0);
      }
    for (int vk = 1; vk < 256; vk++)
      if (g_in->keys[vk] && scan[vk] && scan[vk] < size) ((uint8_t*)out)[scan[vk]] = 0x80;
    return S_OK;
  }
  static int32_t lastX, lastY;  // DIMOUSESTATE: x, y, wheel, buttons
  int32_t x = g_in->x, y = g_in->y;
  if (size < 16) return S_OK;
  ((int32_t*)out)[0] = x - lastX, ((int32_t*)out)[1] = y - lastY;
  lastX = x, lastY = y;
  for (DWORD i = 0; i < 8 && 12 + i < size; i++) ((uint8_t*)out)[12 + i] = g_in->buttons[i] ? 0x80 : 0;
  return S_OK;
}

typedef HRESULT(WINAPI* CreateDeviceFn)(void*, const GUID&, void**, void*);
CreateDeviceFn g_createDevice;
HRESULT WINAPI CreateDevice(void* self, const GUID& id, void** out, void* outer) {
  HRESULT r = g_createDevice(self, id, out, outer);
  if (FAILED(r) || !*out) return r;
  auto** table = *(void***)*out;
  uint32_t caps[11] = {sizeof caps};  // DIDEVCAPS: size, flags, type ..
  if (FAILED(((HRESULT(WINAPI*)(void*, void*))table[3])(*out, caps))) return r;
  uint8_t type = (uint8_t)caps[2];
  if (type != 0x12 && type != 0x13) return r;
  Table* t = nullptr;
  for (Table& x : g_tables)
    if (!t && (!x.at || x.at == table)) t = &x;
  Device* d = nullptr;
  for (int i = 0; i < g_deviceCount; i++)
    if (g_devices[i].self == *out) d = &g_devices[i];  // an address used again
  if (!t || (!d && g_deviceCount == 32)) {
    Log("test input: too many devices");
    return r;
  }
  if (!d) d = &g_devices[g_deviceCount++];
  d->self = *out, d->type = type;
  if (!t->at) {
    memcpy(t->old, table, sizeof t->old);
    t->at = table;
    const struct {
      int method;
      void* fn;
    } ours[] = {{7, (void*)&Nothing<7>},     {8, (void*)&Nothing<8>},     {25, (void*)&Nothing<25>},
                {9, (void*)&GetDeviceState}, {10, (void*)&GetDeviceData}, {13, (void*)&SetCooperativeLevel}};
    for (auto& o : ours) WriteMem((uintptr_t)&table[o.method], &o.fn, sizeof o.fn);
  }
  Log("test input: %s", type == 0x13 ? "keyboard" : "mouse");
  return r;
}

typedef HRESULT(WINAPI* CreateInputFn)(HINSTANCE, DWORD, const void*, void**, void*);
CreateInputFn g_createInput;
HRESULT WINAPI CreateInputHook(HINSTANCE inst, DWORD ver, const void* riid, void** out, void* outer) {
  HRESULT r = g_createInput(inst, ver, riid, out, outer);
  if (FAILED(r) || !*out || g_createDevice) return r;
  void** table = *(void***)*out;
  g_createDevice = (CreateDeviceFn)table[3];
  void* fn = (void*)&CreateDevice;
  WriteMem((uintptr_t)&table[3], &fn, sizeof fn);
  return r;
}

// ---- pictures ----
void TakePicture(IDirect3DDevice9* dev, IDirect3DSurface9* back) {
  IDirect3DSurface9 *whole = nullptr, *scaled = nullptr, *mem = nullptr;
  D3DSURFACE_DESC d;
  D3DLOCKED_RECT r;
  HRESULT hr = back->GetDesc(&d);
  // Two steps: a surface with antialiasing cannot change its size on the way
  if (SUCCEEDED(hr)) hr = dev->CreateRenderTarget(d.Width, d.Height, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &whole, nullptr);
  if (SUCCEEDED(hr)) hr = dev->CreateRenderTarget(960, 540, D3DFMT_X8R8G8B8, D3DMULTISAMPLE_NONE, 0, FALSE, &scaled, nullptr);
  if (SUCCEEDED(hr)) hr = dev->CreateOffscreenPlainSurface(960, 540, D3DFMT_X8R8G8B8, D3DPOOL_SYSTEMMEM, &mem, nullptr);
  if (SUCCEEDED(hr)) hr = dev->StretchRect(back, nullptr, whole, nullptr, D3DTEXF_NONE);
  if (SUCCEEDED(hr)) hr = dev->StretchRect(whole, nullptr, scaled, nullptr, D3DTEXF_LINEAR);
  if (SUCCEEDED(hr)) hr = dev->GetRenderTargetData(scaled, mem);
  if (SUCCEEDED(hr)) hr = mem->LockRect(&r, nullptr, D3DLOCK_READONLY);
  if (SUCCEEDED(hr)) {
    for (int y = 0; y < 540; y++) memcpy(g_in->picture[y], (uint8_t*)r.pBits + y * r.Pitch, sizeof g_in->picture[y]);
    mem->UnlockRect();
  } else {
    Log("test input: no picture, %08lx", hr);
  }
  for (IDirect3DSurface9* s : {whole, scaled, mem})
    if (s) s->Release();
  if (SUCCEEDED(hr)) InterlockedExchange(&g_in->done, g_in->want);
}

// The game presents through a swap chain of its own, never through the device (seen).
typedef HRESULT(WINAPI* PresentChainFn)(IDirect3DSwapChain9*, const RECT*, const RECT*, HWND, const RGNDATA*, DWORD);
PresentChainFn g_presentChain;
HRESULT WINAPI PresentChainHook(IDirect3DSwapChain9* chain, const RECT* src, const RECT* dst, HWND wnd, const RGNDATA* dirty, DWORD flags) {
  IDirect3DDevice9* dev;
  IDirect3DSurface9* back;
  if (g_in->want != g_in->done && SUCCEEDED(chain->GetBackBuffer(0, D3DBACKBUFFER_TYPE_MONO, &back))) {
    if (SUCCEEDED(back->GetDevice(&dev))) {
      TakePicture(dev, back);
      dev->Release();
    }
    back->Release();
  }
  return g_presentChain(chain, src, dst, wnd, dirty, flags);
}
void Replace(void** table, int method, void* fn) { WriteMem((uintptr_t)&table[method], &fn, sizeof fn); }

typedef HRESULT(WINAPI* CreateD3DDeviceFn)(IDirect3D9*, UINT, D3DDEVTYPE, HWND, DWORD, D3DPRESENT_PARAMETERS*, IDirect3DDevice9**);
CreateD3DDeviceFn g_createD3DDevice;
HRESULT WINAPI CreateD3DDeviceHook(IDirect3D9* d3d, UINT adapter, D3DDEVTYPE type, HWND wnd, DWORD flags, D3DPRESENT_PARAMETERS* pp,
                                   IDirect3DDevice9** out) {
  HRESULT r = g_createD3DDevice(d3d, adapter, type, wnd, flags, pp, out);
  if (FAILED(r) || !out || !*out || g_presentChain) return r;
  IDirect3DSwapChain9* chain = nullptr;
  if (SUCCEEDED((*out)->GetSwapChain(0, &chain))) {
    void** methods = *(void***)chain;
    g_presentChain = (PresentChainFn)methods[3];
    Replace(methods, 3, (void*)&PresentChainHook);
    chain->Release();
  }
  Log("test input: pictures %s", g_presentChain ? "ok" : "FAIL");
  return r;
}
typedef IDirect3D9*(WINAPI* CreateD3DFn)(UINT);
CreateD3DFn g_createD3D;
IDirect3D9* WINAPI CreateD3DHook(UINT version) {
  IDirect3D9* d3d = g_createD3D(version);
  if (!d3d || g_createD3DDevice) return d3d;
  void** table = *(void***)d3d;
  g_createD3DDevice = (CreateD3DDeviceFn)table[16];
  Replace(table, 16, (void*)&CreateD3DDeviceHook);
  return d3d;
}

// ---- window ----
WNDPROC g_proc;
LRESULT CALLBACK WindowProc(HWND wnd, UINT msg, WPARAM w, LPARAM l) {
  switch (msg) {
    case WM_MOUSEMOVE:
      if (w != kOurs) return DefWindowProcA(wnd, msg, w, l);
      w = 0;
      break;
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
    case WM_SETCURSOR:  // the game hides the pointer
    case WM_CHAR: return DefWindowProcA(wnd, msg, w, l);
  }
  return CallWindowProcA(g_proc, wnd, msg, w, l);
}

// The game takes note of the focus only once its input is there: again until it reads a device.
void CALLBACK FocusTimer(HWND wnd, UINT, UINT_PTR id, DWORD) {
  if (g_read) KillTimer(wnd, id);
  else CallWindowProcA(g_proc, wnd, WM_SETFOCUS, 0, 0);
}

typedef HWND(WINAPI* CreateFn)(DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID);
CreateFn g_create;
HWND WINAPI CreateHook(DWORD ex, LPCSTR cls, LPCSTR title, DWORD style, int x, int y, int w, int h, HWND parent, HMENU menu, HINSTANCE inst,
                       LPVOID p) {
  bool game = !IS_INTRESOURCE(cls) && !strcmp(cls, "PrinceOfPersia");
  HWND wnd = g_create(ex, cls, title, game ? style & ~WS_VISIBLE : style, x, y, w, h, parent, menu, inst, p);
  if (!game || !wnd) return wnd;
  g_window = wnd;
  g_proc = (WNDPROC)SetWindowLongPtrA(wnd, GWLP_WNDPROC, (LONG_PTR)&WindowProc);
  if (style & WS_VISIBLE) ShowWindow(wnd, SW_SHOWNOACTIVATE);
  SetTimer(wnd, kOurs, 200, &FocusTimer);
  return wnd;
}
typedef BOOL(WINAPI* ShowFn)(HWND, int);
ShowFn g_show;
BOOL WINAPI ShowHook(HWND wnd, int cmd) { return g_show(wnd, wnd == g_window && cmd != SW_HIDE ? SW_SHOWNOACTIVATE : cmd); }
typedef BOOL(WINAPI* SetPosFn)(HWND, HWND, int, int, int, int, UINT);
SetPosFn g_setPos;
BOOL WINAPI SetPosHook(HWND wnd, HWND after, int x, int y, int w, int h, UINT flags) {
  return g_setPos(wnd, after, x, y, w, h, flags | SWP_NOACTIVATE | SWP_NOZORDER);
}
HWND WINAPI ForegroundHook() { return g_window ? g_window : GetForegroundWindow(); }
BOOL WINAPI NoWindow(HWND) { return TRUE; }
HWND WINAPI SameWindow(HWND wnd) { return wnd; }
BOOL WINAPI NoClip(const RECT*) { return TRUE; }
BOOL WINAPI NoCursorPos(int, int) { return TRUE; }

}  // namespace

void InstallTestInput() {
  char name[64];
  DWORD n = GetEnvironmentVariableA("UNSEALED_TEST_INPUT", name, sizeof name);
  if (!n || n >= sizeof name) return;
  HANDLE map = OpenFileMappingA(FILE_MAP_WRITE, FALSE, name);
  g_in = map ? (Shared*)MapViewOfFile(map, FILE_MAP_WRITE, 0, 0, sizeof(Shared)) : nullptr;
  if (!g_in) {
    Log("test input: no shared memory %s, the real devices are used", name);
    return;
  }
  g_create = (CreateFn)HookIat("USER32.dll", "CreateWindowExA", (void*)&CreateHook, nullptr);
  g_createInput = (CreateInputFn)HookIat("DINPUT8.dll", "DirectInput8Create", (void*)&CreateInputHook, nullptr);
  g_createD3D = (CreateD3DFn)HookIat("d3d9.dll", "Direct3DCreate9", (void*)&CreateD3DHook, nullptr);
  g_show = (ShowFn)HookIat("USER32.dll", "ShowWindow", (void*)&ShowHook, nullptr);
  g_setPos = (SetPosFn)HookIat("USER32.dll", "SetWindowPos", (void*)&SetPosHook, nullptr);
  bool front = HookIat("USER32.dll", "GetForegroundWindow", (void*)&ForegroundHook, nullptr);
  HookIat("USER32.dll", "SetForegroundWindow", (void*)&NoWindow, nullptr);
  HookIat("USER32.dll", "BringWindowToTop", (void*)&NoWindow, nullptr);
  HookIat("USER32.dll", "SetFocus", (void*)&SameWindow, nullptr);  // those that a build does not import stay out
  HookIat("USER32.dll", "SetActiveWindow", (void*)&SameWindow, nullptr);
  HookIat("USER32.dll", "SetCapture", (void*)&SameWindow, nullptr);
  HookIat("USER32.dll", "ClipCursor", (void*)&NoClip, nullptr);
  HookIat("USER32.dll", "SetCursorPos", (void*)&NoCursorPos, nullptr);
  Log("test input: hooks %s %s %s %s %s", g_create ? "ok" : "FAIL", g_createInput ? "ok" : "FAIL", g_show && g_setPos ? "ok" : "FAIL",
      front ? "ok" : "FAIL", g_createD3D ? "ok" : "FAIL");
}

bool GameHasFocus() {
  if (g_in) return true;
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}
void TestKey(int vk, bool down) {
  if (g_in) g_in->keys[vk] = down;
}
void TestButton(int button, bool down) {
  if (g_in) g_in->buttons[button] = down;
}
bool KeyDown(int vk) { return g_in ? vk > 0 && vk < 256 && g_in->keys[vk] : GetAsyncKeyState(vk) < 0; }
