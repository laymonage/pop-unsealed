#pragma once
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

// Shaders for keys that the game's shader cache lacks (see shadercache.cpp). Works without the Epilogue too.
bool HookShaderLookup();  // may be called more than once

// A shader of our own, as HLSL with VSMain and PSMain, that reads only the picture (post effects).
bool AddShader(uint32_t key, const char* source);

// Where else the lookup asks: `find` for a finished blob (stays valid), `build` to compile one (empty = cannot). Never called by two threads at once.
typedef const uint8_t* (*FindShaderFn)(uint32_t lo, uint32_t hi);
typedef std::vector<uint8_t> (*BuildShaderFn)(uint32_t lo, uint32_t hi);
void SetShaderSource(FindShaderFn find, BuildShaderFn build);

// Direct3D's compiler, the one the game was built with.
typedef std::vector<std::pair<std::string, std::string>> ShaderMacros;
bool FindShaderCompiler();  // needed before CompileShader
std::vector<uint32_t> CompileShader(const std::string& src, const ShaderMacros& macros, const char* entry, const char* profile);
// Instructions of a shader without declarations and definitions; `inputs` receives VTXOUT_<semantic><n> of its inputs.
uint32_t ScanShader(const std::vector<uint32_t>& code, ShaderMacros* inputs);
uint64_t HashShader(const std::vector<uint32_t>& code);  // identity of the code for the engine's shader maps
