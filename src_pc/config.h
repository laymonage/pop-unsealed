#pragma once
// Settings of the mod: repop.ini next to the game exe (template: src_pc/repop.ini). Without the file everything is off.
bool ConfigOn(const char* section, const char* key);
void ConfigText(const char* section, const char* key, char* out, unsigned size);  // "" = not set
