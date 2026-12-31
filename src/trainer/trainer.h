#pragma once
void InstallTrainer();
bool TrainerOneHitKill();  // unsealed.ini [Trainer]

// The cheats, called by InstallTrainer if they are on.
void InstallOneHitKill();  // onehitkill.cpp
void InstallNoDamage();    // fightcheats.cpp
void InstallElikaUp();     // fightcheats.cpp
void InstallNoclip();      // noclip.cpp

// Noclip can be switched while the game runs, by its key or by calling this (game thread).
void NoclipSet(bool on);
bool NoclipOn();
void NoclipTick();  // game thread, every frame
