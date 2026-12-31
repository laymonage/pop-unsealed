#pragma once
void InstallTrainer();
bool TrainerOneHitKill();  // unsealed.ini [Trainer]

// The cheats, called by InstallTrainer if they are on.
void InstallOneHitKill();  // onehitkill.cpp
void InstallNoDamage();    // fightcheats.cpp
void InstallElikaUp();     // fightcheats.cpp
