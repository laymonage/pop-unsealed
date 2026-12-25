#pragma once
// Settings of the mod: unsealed.ini next to the game exe (template: src/unsealed.ini). Without the file everything is off.
bool ConfigOn(const char* section, const char* key);
void ConfigText(const char* section, const char* key, char* out, unsigned size);  // "" = not set
