#include "core/config.h"
#include <windows.h>
#include <cstdlib>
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
int KeyCode(const char* name) {
  static const struct {
    const char* name;
    int vk;
  } kNames[] = {{"Space", VK_SPACE}, {"Enter", VK_RETURN}, {"Tab", VK_TAB},       {"Backspace", VK_BACK},
                {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Delete", VK_DELETE}, {"End", VK_END}};
  for (auto& k : kNames)
    if (!_stricmp(name, k.name)) return k.vk;
  if (name[0] && !name[1]) {
    int c = name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0];
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : 0;
  }
  int f = (name[0] == 'F' || name[0] == 'f') ? atoi(name + 1) : 0;
  return f >= 1 && f <= 12 ? VK_F1 + f - 1 : 0;
}
