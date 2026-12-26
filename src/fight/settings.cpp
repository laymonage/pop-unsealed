// The Epilogue's own difficulty table (DLCGameplaySettingsAddon): slow motion of the complex attacks, how enemies react to being attacked, ...
// The TU stores the addon at PopGameplaySettings +0x394 while the DLC world is loaded, and 8263AAB8 returns its row instead of the main game's
// (+0x24c + 36 * level). PC's 0x6C06F0 is the same function without the addon.
// The addon's single values (8263E258..8263E3D8) replace settings that PC reads directly, so they are written into the settings while the
// Epilogue is the selected game.
#include "fight/settings.h"
#include "dlc/classes.h"
#include "dlc/dlcworld.h"
#include "fight/duel.h"
#include "core/engine.h"
#include "fight/fighters.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>

namespace {

constexpr uint32_t kAddon = 0xdec10069;
constexpr uint32_t kLevels = 5, kRow = 9;  // GlobalDifficultySettings: float 2, int 5, float 2

// Single values: offset in PC's settings, in the addon's body after the rows (before / after the id list), in the TU's addon.
struct Value {
  uint32_t settings, body;
  bool afterList;
  const char* what;
  uint32_t v, old;
};
Value g_values[] = {
    {0x08, 8, false, "pace: time step (low half)"},  // +0x08, u64: with time, his losses and his health the enemy's level goes down
    {0x0c, 12, false, "pace: time step (high half)"},
    {0x20, 0, false, "pace: divisor 1"},                           // +0x10
    {0x24, 4, false, "pace: divisor 2"},                           // +0x14
    {0x3c, 16, false, "complex attack: slow motion"},              // +0x18
    {0x94, 20, false, "wait before Elika is fetched"},             // +0x1c
    {0x4c, 0, true, "Elika down: time"},                           // +0x28
    {0x50, 4, true, "Elika down: wait before she can be helped"},  // +0x2c
    {0x88, 8, true, "he may deflect after a hit: 1 in"},           // +0x30, 8263E398; rolled in event 0xd, which duelevents.cpp skips
};
uint8_t* g_changed;  // the settings object that got the addon's values

// Body of the addon: 5 x {u32 object id, u32 class id, row}, the single values, u32 n, n ids, more values.
float g_rows[kLevels][kRow];
bool Load() {
  static const void* from;  // the addon may be loaded again elsewhere
  void* addon = DuelObjById(kAddon);
  static bool missing;
  if (!addon && !missing) Log("settings: the Epilogue's difficulty table is not loaded");
  missing = !addon;
  if (!addon) return false;
  if (addon == from) return true;
  uint32_t len = 0;
  const uint8_t* b = DlcOpaqueBlob(addon, &len);
  if (!b || len < kLevels * (8 + sizeof g_rows[0])) return false;
  for (uint32_t i = 0; i < kLevels; i++) memcpy(g_rows[i], b + i * (8 + sizeof g_rows[0]) + 8, sizeof g_rows[0]);
  const uint32_t rows = kLevels * (8 + sizeof g_rows[0]), list = rows + 24;
  uint32_t ids = 0;
  if (len >= list + 4) memcpy(&ids, b + list, 4);
  if (len < list + 4 || ids > 100 || len < list + 4 + ids * 4 + 12) {
    Log("settings: unexpected addon body");
    return false;
  }
  for (Value& v : g_values) memcpy(&v.v, b + (v.afterList ? list + 4 + ids * 4 : rows) + v.body, 4);
  from = addon;
  const float* r = g_rows[1];
  auto* n = (const int*)r;
  Log("settings: Epilogue difficulty table, level 1: %.2f %.2f / %d %d %d %d / %d / %.2f / %.2f", r[0], r[1], n[2], n[3], n[4], n[5], n[6],
      r[7], r[8]);
  return true;
}

uint8_t* Settings() { return *(uint8_t**)Sym("g_GameplaySettingsPtr"); }

// 0x6C06F0, replaced as a whole: { return settings + 0x24c + 36 * level; }
float* __fastcall RowHook(uint8_t* settings, void*) {
  uint32_t level = *(uint32_t*)(fighters::DuelMgr() + 0x880);
  return level < kLevels && EpilogueActive() && Load() ? g_rows[level] : (float*)(settings + 0x24c) + kRow * level;
}

}  // namespace

void SettingsTick() {
  uint8_t* s = Settings();
  if (!EpilogueActive()) {
    if (g_changed && g_changed == s) {
      for (const Value& v : g_values) memcpy(s + v.settings, &v.old, 4);
      Log("settings: the main game's values are back");
    }
    g_changed = nullptr;
    return;
  }
  if (!s || !Load()) return;
  bool fresh = g_changed != s;
  g_changed = s;
  for (Value& v : g_values) {
    uint32_t now = *(uint32_t*)(s + v.settings);
    if (now == v.v && !fresh) continue;  // otherwise new, or loaded again
    v.old = now;
    *(uint32_t*)(s + v.settings) = v.v;
    Log("settings: +%02x %s: %u / %g -> %u / %g", v.settings, v.what, v.old, *(float*)&v.old, v.v, *(float*)&v.v);
  }
}

// The level of a fight is 4 * (fights won) / (settings +0x18) + 1, 4 at most, unless its DuelArenaEvent sets one. The number of fights is at
// settings +0x14 for both games. A saved game sets it, New game does not.
int* FightsWon() {
  uint8_t* s = Settings();
  return s ? (int*)(s + 0x14) : nullptr;
}

void SettingsTestTick() {
  static const bool on = GetEnvironmentVariableA("UNSEALED_TEST_DUELLOG", nullptr, 0) != 0;
  uint8_t* s = on ? Settings() : nullptr;
  if (!s) return;
  uint8_t* m = fighters::DuelMgr();
  static int last[5] = {-1};
  int now[5] = {EpilogueActive(), *FightsWon(), m ? *(int*)(m + 0x880) : -1, m ? *(int*)(m + 0x790) : -1, 0};
  for (const Value& v : g_values) now[4] += *(uint32_t*)(s + v.settings) == v.v;
  if (!memcmp(now, last, sizeof now)) return;
  memcpy(last, now, sizeof now);
  Log("test: settings %p, %s: %d of %d fights counted, level %d (set by the fight: %d), %d of %u values are the Epilogue's", s,
      now[0] ? "Epilogue" : "main game", now[1], *(int*)(s + 0x18), now[2], now[3], now[4], (unsigned)_countof(g_values));
}

void InstallSettingsHooks() {
  auto* f = (const uint8_t*)Sym("GameplaySettings_Difficulty");
  static const uint8_t kStart[] = {0x56, 0x8B, 0xF1, 0xE8}, kEnd[] = {0x8D, 0x84, 0x86, 0x4C, 0x02, 0x00, 0x00, 0x5E, 0xC3};
  if (memcmp(f, kStart, sizeof kStart) || memcmp(f + 0x11, kEnd, sizeof kEnd)) {
    Log("settings: unexpected code, the main game's difficulty table stays");
    return;
  }
  uint8_t jmp[5] = {0xE9};
  *(int32_t*)(jmp + 1) = (int32_t)((uintptr_t)&RowHook - ((uintptr_t)f + 5));
  WriteMem((uintptr_t)f, jmp, sizeof jmp);
}
