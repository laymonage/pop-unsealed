#pragma once
#include <cstdint>

void InstallTrainer();
bool TrainerOneHitKill();  // unsealed.ini [Trainer]

// The cheats, called by InstallTrainer if they are on.
void InstallOneHitKill();  // onehitkill.cpp
void InstallNoDamage();    // fightcheats.cpp
void InstallElikaUp();     // fightcheats.cpp
bool InstallNoclip();      // noclip.cpp; true if it has a key
bool InstallFreeCam();     // freecam.cpp; the same

// These can be switched while the game runs, by their keys or by calling this (game thread).
uint8_t* PrinceEntity();  // noclip.cpp; null in the main menu
void NoclipSet(bool on);
bool NoclipOn();
void NoclipTick();  // game thread, every frame
void FreeCamSet(bool on);
bool FreeCamOn();
void FreeCamTick();
