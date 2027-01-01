// Tests only: UNSEALED_TEST_ROUTE=1 records a session, as material for automatic play-throughs: tools/route.py starts such a session and sums it up.
//
// unsealed\route\<date time>\route.tsv, one event per line: ms since the start, tick count (the one in unsealed.log), kind, values:
//   pos     x y z, movement mode (Actor_MoveMode), fight (state of the duel manager, 0 = on), flags: n noclip, f free camera, c cutscene, p paused
//           five times a second while something of it changes
//   scene   entity, old state, new state, cutscene or -      every scene of the world: what the triggers start (3 = plays)
//   region  id                                               part of the world that is loaded
//   duel    state, entity of the enemy
//   save    file                                             copied into saves\, with the time before its name
//   mark    number                                           key F8: "look at this", with a picture
#include "core/routelog.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/testinput.h"
#include "extras/cutscene.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include "trainer/controls.h"
#include "trainer/trainer.h"
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {

FILE* g_file;
char g_dir[MAX_PATH], g_saves[MAX_PATH];
ULONGLONG g_start, g_since;  // g_since: file time, older saves are not copied
SRWLOCK g_lock = SRWLOCK_INIT;

int MoveMode(uint8_t* e) {
  void* actor = ((void*(__thiscall*)(void*))Sym("Entity_GetActor"))(e);
  void* mc = actor ? ((void*(__thiscall*)(void*))(*(void***)actor)[64])(actor) : nullptr;
  return mc ? ((int(__thiscall*)(void*, int))Sym("Actor_MoveMode"))(mc, 1) : -1;
}

void PositionTick(ULONGLONG now) {
  static ULONGLONG last;
  static float at[3];
  static int mode = -2, fight = -2;
  static char flags[8] = "?";
  if (now - last < 200) return;
  uint8_t* e = PrinceEntity();
  if (!e) return;
  auto* p = (float*)(e + 0x40);
  uint8_t* m = fighters::DuelMgr();
  int newFight = m ? *(int*)(m + 0x34) : -1, newMode = MoveMode(e);
  char f[8], *w = f;
  if (NoclipOn()) *w++ = 'n';
  if (FreeCamOn()) *w++ = 'f';
  if (now - CutsceneLastPlayed() < 300) *w++ = 'c';
  if (GamePaused()) *w++ = 'p';
  if (w == f) *w++ = '-';
  *w = 0;
  if (fabsf(p[0] - at[0]) + fabsf(p[1] - at[1]) + fabsf(p[2] - at[2]) < 0.1f && newMode == mode && newFight == fight && !strcmp(f, flags))
    return;
  last = now, mode = newMode, fight = newFight;
  memcpy(at, p, sizeof at);
  strcpy(flags, f);
  RouteEvent("pos", "%.2f\t%.2f\t%.2f\t%d\t%d\t%s", p[0], p[1], p[2], mode, fight, flags);
}

void DuelTick(ULONGLONG) {
  static int state = -2;
  static uint32_t foe;
  uint8_t* m = fighters::DuelMgr();
  if (!m) return;
  uint8_t* e = fighters::Entity(fighters::Foe(m));
  uint32_t id = e ? DuelObjId(e) : 0;
  int now = *(int*)(m + 0x34);
  if (now == state && id == foe) return;
  state = now, foe = id;
  RouteEvent("duel", "%d\t%08x", now, id);
}

// A new or changed file is copied one second after its last change.
void SavesTick(ULONGLONG now) {
  static ULONGLONG last;
  if (!g_saves[0] || now - last < 1000) return;
  last = now;
  char pattern[MAX_PATH + 16];
  snprintf(pattern, sizeof pattern, "%s\\*.PoPSavedGame", g_saves);
  WIN32_FIND_DATAA d;
  HANDLE h = FindFirstFileA(pattern, &d);
  if (h == INVALID_HANDLE_VALUE) return;
  FILETIME t;
  GetSystemTimeAsFileTime(&t);
  ULONGLONG clock = (ULONGLONG)t.dwHighDateTime << 32 | t.dwLowDateTime, newest = 0;
  do {
    ULONGLONG w = (ULONGLONG)d.ftLastWriteTime.dwHighDateTime << 32 | d.ftLastWriteTime.dwLowDateTime;
    if (w <= g_since || clock - w < 10000000) continue;
    char from[MAX_PATH * 2], to[MAX_PATH * 2];
    snprintf(from, sizeof from, "%s\\%s", g_saves, d.cFileName);
    snprintf(to, sizeof to, "%s\\saves\\%07llu %s", g_dir, now - g_start, d.cFileName);
    if (!CopyFileA(from, to, FALSE)) continue;
    RouteEvent("save", "%s", d.cFileName);
    if (w > newest) newest = w;
  } while (FindNextFileA(h, &d));
  FindClose(h);
  if (newest) g_since = newest;
}

// The largest visible window of this process. Not the one in front: in a test run that can be another program's.
HWND GameWindow() {
  struct Best {
    HWND wnd;
    LONG area;
  } best = {};
  EnumWindows(
      [](HWND w, LPARAM p) -> BOOL {
        DWORD pid;
        RECT r;
        GetWindowThreadProcessId(w, &pid);
        auto* b = (Best*)p;
        if (pid == GetCurrentProcessId() && IsWindowVisible(w) && GetClientRect(w, &r) && r.right * r.bottom > b->area)
          *b = {w, r.right * r.bottom};
        return TRUE;
      },
      (LPARAM)&best);
  return best.wnd;
}
// Not in exclusive full screen.
void Picture(const wchar_t* path) {
  using namespace Gdiplus;
  static ULONG_PTR token;
  GdiplusStartupInput in;
  if (!token && GdiplusStartup(&token, &in, nullptr) != Ok) return;
  HWND wnd = GameWindow();
  RECT r;
  if (!wnd || !GetClientRect(wnd, &r) || r.right <= 0 || r.bottom <= 0) return;
  HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
  HBITMAP bmp = CreateCompatibleBitmap(screen, r.right, r.bottom);
  HGDIOBJ old = SelectObject(dc, bmp);
  PrintWindow(wnd, dc, 1 | 2);  // PW_CLIENTONLY | PW_RENDERFULLCONTENT: only the game's picture, whatever covers it
  SelectObject(dc, old);
  static const CLSID jpeg = {0x557cf401, 0x1a04, 0x11d3, {0x9a, 0x73, 0x00, 0x00, 0xf8, 0x1e, 0xf3, 0x2e}};
  {
    Bitmap b(bmp, nullptr);
    if (b.Save(path, &jpeg) != Ok) Log("route: no picture");
  }
  DeleteObject(bmp);
  DeleteDC(dc);
  ReleaseDC(nullptr, screen);
}

void MarkTick() {
  static bool down;
  static int n;
  bool now = GameHasFocus() && KeyDown(VK_F8);
  if (now && !down) {
    RouteEvent("mark", "%d", ++n);
    Log("route: mark %d", n);
    wchar_t path[MAX_PATH + 32];
    swprintf(path, _countof(path), L"%hs\\mark_%02d.jpg", g_dir, n);
    Picture(path);
    MessageBeep(MB_OK);
  }
  down = now;
}

typedef int(WINAPI* PeekFn)(void* msg, void* wnd, UINT a, UINT b, UINT c);
PeekFn g_peek;
int WINAPI PeekHook(void* msg, void* wnd, UINT a, UINT b, UINT c) {  // the game thread, at least once a frame
  ULONGLONG now = GetTickCount64();
  MarkTick();
  PositionTick(now);
  DuelTick(now);
  SavesTick(now);
  return g_peek(msg, wnd, a, b, c);
}

}  // namespace

int PrinceMoveMode(unsigned char* prince) { return MoveMode(prince); }
bool RouteOn() { return g_file != nullptr; }

void RouteEvent(const char* kind, const char* fmt, ...) {
  if (!g_file) return;
  char text[512];
  va_list v;
  va_start(v, fmt);
  vsnprintf(text, sizeof text, fmt, v);
  va_end(v);
  AcquireSRWLockExclusive(&g_lock);
  fprintf(g_file, "%llu\t%lu\t%s\t%s\n", GetTickCount64() - g_start, GetTickCount(), kind, text);
  fflush(g_file);
  ReleaseSRWLockExclusive(&g_lock);
}

void InstallRouteLog() {
  char v[MAX_PATH];
  if (!GetEnvironmentVariableA("UNSEALED_TEST_ROUTE", v, sizeof v)) return;
  SYSTEMTIME t;
  GetLocalTime(&t);
  char root[MAX_PATH];
  snprintf(root, sizeof root, "%s\\..\\route", LogDir());
  CreateDirectoryA(root, nullptr);
  int n = snprintf(g_dir, sizeof g_dir, "%s\\%04d%02d%02d_%02d%02d%02d", root, t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
  if (n < 0 || n > MAX_PATH - 40) return;
  CreateDirectoryA(g_dir, nullptr);
  char path[MAX_PATH + 16];
  snprintf(path, sizeof path, "%s\\saves", g_dir);
  CreateDirectoryA(path, nullptr);
  if (GetEnvironmentVariableA("UNSEALED_TEST_DOCS", v, sizeof v)) snprintf(g_saves, sizeof g_saves, "%.200s\\Prince of Persia\\Save", v);
  g_start = GetTickCount64();
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  g_since = (ULONGLONG)ft.dwHighDateTime << 32 | ft.dwLowDateTime;
  snprintf(path, sizeof path, "%s\\route.tsv", g_dir);
  g_file = fopen(path, "w");
  g_peek = g_file ? (PeekFn)HookIat("USER32.dll", "PeekMessageA", (void*)&PeekHook, nullptr) : nullptr;
  Log("route: %s, %s", g_peek ? "recording" : "FAILED", path);
}
