#pragma once
// Duel arenas / enemy spawning: diagnostics and the title update's EnemySpawnEvent (duel.cpp).
void InstallDuelHooks();
void DuelTick();  // once per frame (PeekMessage hook)
