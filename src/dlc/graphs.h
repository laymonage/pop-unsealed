#pragma once

// Rules the Epilogue adds to graphs of the base game: tutorial hints, dialogue, music, effects (see graphs.cpp).
void InstallGraphHooks();
void ArmGraphAddons();   // call once, before the DLCWorld entry loads
void GraphAddonsTick();  // game thread, every frame
