#pragma once
#include <cstdint>
// What the player used last: a controller, or keyboard and mouse. Called every frame with the game's groups of input devices (hotplug.cpp).
void UpdateLastDevice(void* const* groups, int count);
bool ControllerUsedLast();
