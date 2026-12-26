#include "core/config.h"
#include <windows.h>
#include <cstring>

static bool Path(char (&path)[MAX_PATH + 16]) {
  DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
  if (!n || n >= MAX_PATH) return false;
  char* slash = strrchr(path, '\\');
  strcpy(slash ? slash + 1 : path, "unsealed.ini");
  return true;
}
bool ConfigOn(const char* section, const char* key, bool missing) {
  char path[MAX_PATH + 16];
  return Path(path) ? GetPrivateProfileIntA(section, key, missing, path) != 0 : missing;
}
void ConfigText(const char* section, const char* key, char* out, unsigned size) {
  char path[MAX_PATH + 16];
  *out = 0;
  if (Path(path)) GetPrivateProfileStringA(section, key, "", out, size, path);
}
