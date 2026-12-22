#pragma once
#include <cstdint>

void InstallDuelHooks();
void DuelTick();  // game thread
void DuelForgetArena();  // the other game was selected: its arenas are unloaded, addresses may be used again
// EnemySpawnEvent flag i (TU duel manager +0xba3+i) of the arena in use.
bool DuelEventFlag(int i);
void* DuelObjById(uint32_t id);  // loaded object or nullptr

void InstallStruggleHooks();  // struggle.cpp
bool StruggleSeen(bool reset);  // tests: a struggle is going on (reset: forget it)
