#pragma once
#include <cstdint>

// Tutorial hints and DLC UI strings of the Epilogue (see hints.cpp).
// Text the title update keeps in its own LocStringId table for the NameMap key {domain, crc}, in `lang` (1 = English,
// ...; English when the table has no such language), or nullptr when the key is not one of ours.
const wchar_t* DlcUiText(uint32_t domain, uint32_t crc, uint32_t lang);
// crc of the texts of the Bonus content menu (domain LocMagmaPregame); the names are ours.
constexpr uint32_t kTextBonusContent = 0x0e9b0001, kTextNewOrLoad = 0x0e9b0003, kTextSpoilers = 0x0e9b0004;
uint32_t LocDlcLanguage();      // loc.cpp: language enum of the DLC strings; the game's language until they are loaded
const wchar_t* EpilogueWord();  // loc.cpp: "Epilogue" in that language
void InstallHintHooks();        // before the DLC classes are created: the fresco message
