#pragma once
void InstallSettingsHooks();
void SettingsTick();      // game thread, while the Epilogue is active and once after it is left
int* FightsWon();         // decides the level of a fight; null before the settings are loaded
void SettingsTestTick();  // UNSEALED_TEST_DUELLOG=1: the level of the fights and the settings, in both games
