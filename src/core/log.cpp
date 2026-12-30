#include "core/log.h"
#include <windows.h>
#include <cstdarg>
#include <cstdio>
#include "core/config.h"

static FILE* g_log;
static CRITICAL_SECTION g_cs;
static bool g_on = true;
static volatile LONG g_crashes;  // reports being written

static char g_dir[MAX_PATH];

const char* LogDir() {
  if (!CreateDirectoryA(g_dir, nullptr) && GetLastError() == ERROR_PATH_NOT_FOUND) {
    char parent[MAX_PATH];
    strcpy(parent, g_dir);
    *strrchr(parent, '\\') = 0;
    CreateDirectoryA(parent, nullptr);
    CreateDirectoryA(g_dir, nullptr);
  }
  return g_dir;
}

void LogOpen() {
  InitializeCriticalSection(&g_cs);
  char path[MAX_PATH];
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  char* slash = strrchr(path, '\\');
  strcpy(slash ? slash + 1 : path, "unsealed\\logs");
  strcpy(g_dir, path);
  sprintf(path, "%s\\unsealed.log", LogDir());
  // Keep the last 9 sessions' logs: unsealed.N.log, 1 = newest.
  if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) {
    char from[MAX_PATH], to[MAX_PATH];
    for (int i = 8; i >= 1; i--) {
      sprintf(from, "%s\\unsealed.%d.log", g_dir, i);
      sprintf(to, "%s\\unsealed.%d.log", g_dir, i + 1);
      MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING);
    }
    sprintf(to, "%s\\unsealed.1.log", g_dir);
    MoveFileExA(path, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED);
  }
  g_log = fopen(path, "w");
  SYSTEMTIME t;
  GetLocalTime(&t);
  if (g_log)
    fprintf(g_log, "pop-unsealed " UNSEALED_VERSION " log, session started %04d-%02d-%02d %02d:%02d:%02d\n", t.wYear, t.wMonth, t.wDay,
            t.wHour, t.wMinute, t.wSecond);
  if (!ConfigOn("Troubleshooting", "Log", true)) {
    Log("logging is off (unsealed.ini [Troubleshooting] Log=0), only crashes are written");
    g_on = false;
  }
}

void LogCrash(bool begin) {
  if (begin) InterlockedIncrement(&g_crashes);
  else InterlockedDecrement(&g_crashes);
}

void Log(const char* fmt, ...) {
  if (!g_log || (!g_on && !g_crashes)) return;
  EnterCriticalSection(&g_cs);
  fprintf(g_log, "[%7lu] ", GetTickCount() % 10000000);
  va_list ap;
  va_start(ap, fmt);
  vfprintf(g_log, fmt, ap);
  va_end(ap);
  fputc('\n', g_log);
  fflush(g_log);
  LeaveCriticalSection(&g_cs);
}
