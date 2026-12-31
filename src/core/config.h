#pragma once
// Settings of the mod: unsealed.ini next to the game exe (template: src/unsealed.ini). Without the file everything is off, except where a caller
// passes missing = true.
bool ConfigOn(const char* section, const char* key, bool missing = false);
void ConfigText(const char* section, const char* key, char* out, unsigned size);  // "" = not set
int KeyCode(const char* name);                                                    // virtual key of "Space", "F5", "A" ..., 0 = unknown
