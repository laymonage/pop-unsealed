// Tutorial hints of the Epilogue.
//
// Two things were missing on PC (see notes/epilogue_hints.md):
//  1. The text. The DLC hints are named DLC_TUT_SPRINT / _EXIT and DLC_TUT_MK_WEAK / _EXIT. Their texts are not in the
//     tutorial table of the game (LocMagmaTutorials); the title update keeps them in its own LocStringId table, built
//     in code (0x824466C8, extracted by tools/gen_dlc_strings.py into dlcstrings.inc). The tutorial label asks
//     NameMapFind({0x9f36e49d, crc32(name)}); loc.cpp answers misses through DlcUiText below.
//  2. The rule that shows them: see graphs.cpp.
#include "hints.h"
#include <cstring>
#include <cstdio>

namespace {

struct UiString { int lang, idx; const wchar_t* text; };
const UiString kStrings[] = {
#include "dlcstrings.inc"
};

// LocStringId index -> enum name (crc32 of the exact name is the NameMap key). 5 = DLCCollectedFrescoText, 9..12 hints,
// 13..23 area names in the order of the area codes X01..X0B (TU 0x82659E58).
const char* const kNames[24] = {nullptr, nullptr, nullptr, nullptr, nullptr, "DLCCollectedFrescoText", nullptr, nullptr, nullptr,
                                "DLC_TUT_SPRINT", "DLC_TUT_SPRINT_EXIT", "DLC_TUT_MK_WEAK", "DLC_TUT_MK_WEAK_EXIT",
                                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
constexpr uint32_t kTutorialDomain = 0x9f36e49d, kNameDomain = 0xbd56f760;

uint32_t Crc32(const char* s) {
  uint32_t c = 0xFFFFFFFFu;
  for (; *s; s++) {
    c ^= (uint8_t)*s;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return ~c;
}

const wchar_t* Text(int idx, uint32_t lang) {
  const wchar_t* eng = nullptr;
  for (const UiString& s : kStrings) {
    if (s.idx != idx) continue;
    if ((uint32_t)s.lang == lang) return s.text;
    if (s.lang == 1) eng = s.text;
  }
  return eng;
}

}  // namespace

const wchar_t* DlcUiText(uint32_t domain, uint32_t crc, uint32_t lang) {
  if (domain == kTutorialDomain) {
    for (int i = 0; i < 24; i++)
      if (kNames[i] && Crc32(kNames[i]) == crc) return Text(i, lang);
  } else if (domain == kNameDomain) {
    for (int i = 1; i <= 11; i++) {
      char code[8];
      sprintf(code, "X%02X", i);
      if (Crc32(code) == crc) return Text(12 + i, lang);
    }
  }
  return nullptr;
}
