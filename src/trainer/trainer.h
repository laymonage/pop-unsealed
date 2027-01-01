#pragma once
#include <cstdint>

void InstallTrainer();
bool TrainerBeatImmune(
    uint8_t* duelMgr);     // tests (UNSEALED_TEST_HIT): what a hit does with OneHitKill to an enemy who is immune; false = he is not
bool TrainerOneHitKill();  // unsealed.ini [Trainer]

// The cheats, called by InstallTrainer if they are on.
void InstallOneHitKill();  // onehitkill.cpp
void InstallNoDamage();    // fightcheats.cpp
void InstallElikaUp();     // fightcheats.cpp
bool InstallNoclip();      // noclip.cpp; true if it has a key
bool InstallFreeCam();     // freecam.cpp; the same

// These can be switched while the game runs, by their keys or by calling this (game thread).
uint8_t* PrinceEntity();                                  // noclip.cpp; null in the main menu
const char* GameMovesHim(uint8_t* prince);                // noclip.cpp; why the cheats and tests must not move him now, or null
bool CameraAxes(float (&right)[3], float (&forward)[3]);  // noclip.cpp
void NoclipSet(bool on);
bool NoclipOn();
void NoclipTick();  // game thread, every frame
void FreeCamSet(bool on);
bool FreeCamOn();
void FreeCamTick();
