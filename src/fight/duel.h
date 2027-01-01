#pragma once
#include <cstdint>

void InstallDuelHooks();
void DuelTick();         // game thread
void DuelTestTick();     // the main game runs: only the test teleport
void DuelForgetArena();  // the other game was selected: its arenas are unloaded, addresses may be used again
// EnemySpawnEvent flag i (TU duel manager +0xba3+i) of the arena in use.
bool DuelEventFlag(int i);
// Shape-shifting: removes the enemy of the running fight with its spawner's NPC, and asks the arena's next spawner for its NPC.
bool DuelDropEnemy();
void DuelNextEnemy();
void* MoveEntity(void* entity, const float* pos);  // with his body; pos: 4 floats, aligned to 16; returns the physics component
void* DuelObjById(uint32_t id);                    // loaded object or nullptr
uint32_t DuelObjId(const void* obj);               // 0 = unknown

void InstallStruggleHooks();     // struggle.cpp
bool StruggleSeen(bool reset);   // tests: a struggle is going on (reset: forget it)
unsigned long long TestClock();  // ms, as fast as UNSEALED_TEST_SPEED makes the game
