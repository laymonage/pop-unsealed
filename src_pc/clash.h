#pragma once
void InstallClashHooks();
void ClashTick();  // game thread, every frame
bool ClashAttackRuns();  // the attack that follows the contact of a charge
bool ClashTestReady();  // REPOP_TEST_CLASH: nobody is attacking, the fighters can be moved (true without that test)
