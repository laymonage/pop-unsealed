#pragma once
#include <cstdint>
// Energize plates of the Epilogue (energize.cpp).
void InstallEnergizeHooks();
void EnergizeTick();                                           // game thread, every frame
void EnergizeParamsLoaded(const uint8_t* blob, uint32_t len);  // the part of the params after the Rebound data
