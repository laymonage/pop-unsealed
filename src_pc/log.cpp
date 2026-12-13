#include "log.h"
#include <windows.h>
#include <cstdarg>
#include <cstdio>

static FILE* g_log;
static CRITICAL_SECTION g_cs;

void LogOpen() {
  InitializeCriticalSection(&g_cs);
  char path[MAX_PATH];
  GetModuleFileNameA(nullptr, path, MAX_PATH);
  char* slash = strrchr(path, '\\');
  strcpy(slash ? slash + 1 : path, "repop_dlc.log");
  g_log = fopen(path, "w");
}

void Log(const char* fmt, ...) {
  if (!g_log) return;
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
