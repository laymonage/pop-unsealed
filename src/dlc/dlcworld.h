#pragma once
#include <cstdint>
void InstallWorldHooks();
bool EpilogueInstalled();           // the DLC world's forge is in the game folder
bool EpilogueActive();              // the Epilogue is the selected game (its world stays loaded after going back to the base game)
bool SelectGame(bool epilogue);     // front end only; loads the DLC world the first time (blocks for some seconds)
bool SwitchDone(uint8_t* pregame);  // every frame after SelectGame: true once the selected game may start
