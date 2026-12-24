// The Epilogue's own difficulty table (DLCGameplaySettingsAddon): slow motion of the complex attacks, how enemies react to being attacked, ...
// The TU stores the addon at PopGameplaySettings +0x394 while the DLC world is loaded, and 8263AAB8 returns its row instead of the main game's
// (+0x24c + 36 * level). PC's 0x6C06F0 is the same function without the addon.
#include "settings.h"
#include "classes.h"
#include "dlcworld.h"
#include "duel.h"
#include "engine.h"
#include "fighters.h"
#include "log.h"
#include "patch.h"

namespace {

constexpr uint32_t kAddon = 0xdec10069;
constexpr uint32_t kLevels = 5, kRow = 9;  // GlobalDifficultySettings: float 2, int 5, float 2

// Body of the addon: 5 x {u32 object id, u32 class id, row}, then values that are not used here.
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
  from = addon;
  const float* r = g_rows[1];
  auto* n = (const int*)r;
  Log("settings: Epilogue difficulty table, level 1: %.2f %.2f / %d %d %d %d / %d / %.2f / %.2f", r[0], r[1], n[2], n[3], n[4], n[5], n[6], r[7], r[8]);
  return true;
}

// 0x6C06F0, replaced as a whole: { return settings + 0x24c + 36 * level; }
float* __fastcall RowHook(uint8_t* settings, void*) {
  uint32_t level = *(uint32_t*)(fighters::DuelMgr() + 0x880);
  return level < kLevels && EpilogueActive() && Load() ? g_rows[level] : (float*)(settings + 0x24c) + kRow * level;
}

}  // namespace

void InstallSettingsHooks() {
  auto* f = (const uint8_t*)Sym("GameplaySettings_Difficulty");
  static const uint8_t kStart[] = {0x56, 0x8B, 0xF1, 0xE8}, kEnd[] = {0x8D, 0x84, 0x86, 0x4C, 0x02, 0x00, 0x00, 0x5E, 0xC3};
  if (memcmp(f, kStart, sizeof kStart) || memcmp(f + 0x11, kEnd, sizeof kEnd)) { Log("settings: unexpected code, the main game's difficulty table stays"); return; }
  uint8_t jmp[5] = {0xE9};
  *(int32_t*)(jmp + 1) = (int32_t)((uintptr_t)&RowHook - ((uintptr_t)f + 5));
  WriteMem((uintptr_t)f, jmp, sizeof jmp);
}
