#pragma once
#include <cstdint>

// Tutorial hints and DLC UI strings of the Epilogue (see hints.cpp).
void InstallHintsHooks();
void HintsTick();  // cheap main-thread poll, called from the NameMapFind hook (loc.cpp)
// Text the title update keeps in its own LocStringId table for the NameMap key {domain, crc}, in `lang` (1 = English,
// ...; English when the table has no such language), or nullptr when the key is not one of ours.
const wchar_t* DlcUiText(uint32_t domain, uint32_t crc, uint32_t lang);
uint32_t LocDlcLanguage();  // loc.cpp: language enum of the DLC strings (1 until known)
