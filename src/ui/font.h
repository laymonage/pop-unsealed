#pragma once
#include <cstdint>

enum class FontPatch { Done, OtherFont, AlreadyThere, BadLayout };
FontPatch AddSingleQuotes(uint8_t* blob, uint32_t size);  // one language table of a MagmaMftFile
void InstallFontHooks();
