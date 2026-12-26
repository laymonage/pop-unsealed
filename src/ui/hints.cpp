// Tutorial hints of the Epilogue.
//
// Two things were missing on PC (see notes/epilogue_hints.md):
//  1. The text. The DLC hints are named DLC_TUT_SPRINT / _EXIT and DLC_TUT_MK_WEAK / _EXIT. Their texts are not in the
//     tutorial table of the game (LocMagmaTutorials); the title update keeps them in its own LocStringId table, built
//     in code (0x824466C8, extracted by tools/gen_dlc_strings.py into dlcstrings.inc). The tutorial label asks
//     NameMapFind({0x9f36e49d, crc32(name)}); loc.cpp answers misses through DlcUiText below.
//  2. The rule that shows them: see graphs.cpp.
//
// Fresco message ("You've discovered a new fresco."): each of the ten Ormazd plaques has a scene that fires a
// DLCFrescoEventSeed. In the title update the DLCGamePlayAddon (0xA741C06B) listens for that event (0x82693630), counts it
// for the achievements and shows its TutorialMenuInfo in the tutorial menu. The seed and the addon are stand-ins on PC, so
// the seed's Fire shows the message itself. The counter is not ported (only the achievements read it).
#include "ui/hints.h"
#include "dlc/classes.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstring>
#include <cstdio>

namespace {

struct UiString {
  int lang, idx;
  const wchar_t* text;
};
const UiString kStrings[] = {
#include "ui/dlcstrings.inc"
};

// LocStringId index -> enum name (crc32 of the upper-case name is the NameMap key). 5 = DLCCollectedFrescoText, 9..12 hints,
// 13..23 area names in the order of the area codes X01..X0B (TU 0x82659E58).
const char* const kNames[24] = {nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                "DLCCollectedFrescoText",
                                nullptr,
                                nullptr,
                                nullptr,
                                "DLC_TUT_SPRINT",
                                "DLC_TUT_SPRINT_EXIT",
                                "DLC_TUT_MK_WEAK",
                                "DLC_TUT_MK_WEAK_EXIT",
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr,
                                nullptr};
constexpr uint32_t kTutorialDomain = 0x9f36e49d, kNameDomain = 0xbd56f760;

uint32_t Crc32Upper(const char* s) {  // the NameMap hashes names in upper case
  uint32_t c = 0xFFFFFFFFu;
  for (; *s; s++) {
    c ^= (uint8_t)(*s >= 'a' && *s <= 'z' ? *s - 32 : *s);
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

typedef uint8_t*(__thiscall* FindMenuFn)(void* unused, uint32_t classId);
typedef void*(__thiscall* InfoCtorFn)(void* info);
typedef void(__thiscall* AStrAssignFn)(void* slot, const char* text);
typedef uint8_t(__thiscall* ShowFn)(void* menu, const void* info);
constexpr uint32_t kTutorialMenuClass = 0xe1e797d8;  // TutorialMenuHandler_m, its menu is at +0x74

// Slot 9 of the seed (0x893B50 in the native classes).
void __fastcall FrescoSeedFire(void*, void*, uint32_t, uint32_t, uint32_t) {
  // TutorialMenuInfo: +4 text key, +8 exit text key, +0xc u32, +0x10 f32, +0x14 f32 1.5, +0x18 f32 0.5, +0x20..22 u8.
  // The addon's data equals the constructor's defaults except for the texts and +0xc. The menu copies the struct.
  static uint32_t info[9];
  if (!info[0]) {
    ((InfoCtorFn)Sym("TutorialInfo_Ctor"))(info);
    ((AStrAssignFn)Sym("AString_Assign"))(&info[1], "DLCCollectedFrescoText");
    ((AStrAssignFn)Sym("AString_Assign"))(&info[2], "TUT_FIGHT_ELIKA_KO_EXIT");
    info[3] = 0;
  }
  uint8_t* handler = ((FindMenuFn)Sym("MenuFindHandler"))(nullptr, kTutorialMenuClass);
  void* menu = handler ? *(void**)(handler + 0x74) : nullptr;
  bool shown = menu && ((ShowFn)Sym("TutorialMenu_Show"))(menu, info);
  Log("hints: fresco found, message %s", shown ? "shown" : menu ? "refused by the tutorial menu" : "NOT shown: no tutorial menu");
}

// Three scenes of the Epilogue (Hammam plate, Garden checkpoint, ending) award an achievement of the DLC. The PC game has no
// such achievements and does not load the objects, and AchievementCompletedEventSeed::Fire reads through the empty handle.
typedef void(__thiscall* SeedFireFn)(uint8_t* seed);
SeedFireFn g_achievementFire;
void __fastcall AchievementFireHook(uint8_t* seed, void*) {
  auto* h = *(uint32_t**)(seed + 0x2c);  // Achievement handle {obj, refs, flags, id}
  if (h && (h[2] & 0x10000000) && h[0]) return g_achievementFire(seed);
  Log("hints: achievement %08x is not loaded, ignored", h ? h[3] : 0);
}

// Talk prompt (key T, bottom left). TalkPrompt_Allowed (0x6AE950) shows it only at story progress 2 (game +0x164). The Epilogue
// runs at progress 4 (energize.cpp, as on the 360), and the title update's version (0x826215B0) accepts 2 or 4. The function gets
// the game object with two calls and reads only the progress from the second one, so that call answers 2 for 4.
uint8_t* __cdecl PromptGame() {
  auto* game = ((uint8_t* (*)())Sym("PopGamePlayMgr_Get"))();
  if (!game) return game;
  static uint8_t accepted[0x168];
  static uint32_t logged = 0xffffffff;
  uint32_t progress = *(uint32_t*)(game + 0x164);
  if (progress != logged) Log("hints: talk prompt asked for at story progress %u", logged = progress);
  if (progress != 4 || !EpilogueActive()) return game;
  *(uint32_t*)(accepted + 0x164) = 2;
  return accepted;
}

bool InstallTalkPrompt() {
  static const uint8_t kCompare[] = {0x83, 0xB8, 0x64, 0x01, 0x00, 0x00, 0x02};  // cmp dword ptr [eax+164h], 2
  uintptr_t f = Sym("TalkPrompt_Allowed");
  if (!f || memcmp((void*)(f + 0x46), kCompare, sizeof kCompare)) return false;
  return RedirectCall(f + 0x41, (void*)&PromptGame) != 0;
}

}  // namespace

void InstallHintHooks() {
  if (!InstallTalkPrompt()) Log("hints: talk prompt check NOT patched, the prompt will not show in the Epilogue");
  OverrideDlcVirtual("DLCFrescoEventSeed", 9, (void*)&FrescoSeedFire, nullptr);
  g_achievementFire = (SeedFireFn)Detour(Sym("AchievementSeed_Fire"), (void*)&AchievementFireHook, 6, nullptr);
  if (!g_achievementFire) Log("hints: achievement guard NOT installed");
}

const wchar_t* DlcUiText(uint32_t domain, uint32_t crc, uint32_t lang) {
  if (domain == kTutorialDomain) {
    for (int i = 0; i < 24; i++)
      if (kNames[i] && Crc32Upper(kNames[i]) == crc) return Text(i, lang);
  } else if (domain == kNameDomain) {
    for (int i = 1; i <= 11; i++) {
      char code[8];
      sprintf(code, "X%02X", i);
      if (Crc32Upper(code) == crc) return Text(12 + i, lang);
    }
  }
  if (domain ==
      0xbaef29d8) {  // Bonus content menu: LocStringId 0 DLCTitle, 2 LoadOptionsString, 4 DidNotCompletedMainGame (kTextEpilogue: loc.cpp)
    if (crc == kTextBonusContent) return Text(0, lang);
    if (crc == kTextNewOrLoad) return Text(2, lang);
    if (crc == kTextSpoilers) return Text(4, lang);
  }
  return nullptr;
}
