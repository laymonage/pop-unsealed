#pragma once
#include <cstdint>

constexpr uint32_t kPrinceDuelPackAddon = 0xb6d041ae, kMonsterXDuelPackAddon = 0xb6d043c5;
// Handles that keep the DLC's action blocks loaded: take before the DLC world loads, release after it unloaded.
void HoldDlcActions();
void ReleaseDlcActions();
void InstallActionHooks();
