#pragma once
#include <cstdint>
void InstallClashHooks();
void ClashTick();                          // game thread, every frame
bool ClashAttackRuns();                    // the attack that follows the contact of a charge
bool ClashStunned(const uint8_t* entity);  // the enemy plays the stun after a clash that he lost
void ClashForgetFight();                   // the fight is over: the next one may have another enemy at the same address
bool ClashTestReady();                     // UNSEALED_TEST_CLASH: nobody is attacking, the fighters can be moved (true without that test)
