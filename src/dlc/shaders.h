#pragma once
// Extra shaders for the Epilogue's materials (see shaders.cpp).
#include <cstdint>
void InstallShaderHooks();
// A post effect's shader that the game's cache lacks, as HLSL with VSMain and PSMain. Works without the Epilogue too.
bool AddShader(uint32_t key, const char* source);
