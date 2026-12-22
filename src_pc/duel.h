#pragma once
#include <cstdint>

void InstallDuelHooks();
void DuelTick();  // game thread
// EnemySpawnEvent flag i (TU duel manager +0xba3+i) of the arena in use.
bool DuelEventFlag(int i);
void* DuelObjById(uint32_t id);  // loaded object or nullptr

void InstallStruggleHooks();  // struggle.cpp
bool StruggleSeen();  // a struggle started in this session (tests)
