// Skip a cutscene by holding a key (repop.ini [Cutscenes] HoldToSkip, SkipKey). Our own addition, neither game has it.
//
// A cutscene is a Scene (class 18b8c0de) with +0x7a set. Everything that has to happen in it or after it (start of the fight, spawns, positions,
// autosaves, credits) is a clip on its timeline, and a scene often contains the intro, the fight and the outro. The engine's own ways to
// cut one short leave clips out: 0x8B4420 drops the rest and its consequence, 0x8D7AD0 (jump to a checkpoint) the clips in between. So nothing is
// cut here: the game's clock runs faster, and only while the scene moves the Prince (an ActingClip of its PlayerActor runs), i.e. never in the fight.
#include "cutscene.h"
#include "config.h"
#include "duel.h"
#include "engine.h"
#include "log.h"
#include "patch.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kPlayerActor = 0xfc17d602, kActingClip = 0xf4928ee7, kSoundPlayClip = 0xa22a1bcd, kCreditsClip = 0x1883c49f;
constexpr int kPlaying = 3;          // Scene +0x68
constexpr int kRunning = 2;          // Clip +0x51 & 7; from 3 on it has ended
constexpr float kSpeed = 30;         // at most
constexpr float kMaxStep = 0.5f;     // game seconds in one frame: 30 times at 60 fps, less at lower frame rates
constexpr DWORD kHoldMs = 500, kGapMs = 300;

int g_key = VK_SPACE;
int g_testAfter = -1;                // REPOP_TEST_SKIP=ms: as if the key was held from that long after a cutscene's start
uint32_t g_testScene; DWORD g_testSceneAt, g_firstUpdate;  // REPOP_TEST_SCENE=seconds:entity: start that entity's scene

bool g_acting;                       // set by the scenes' updates of this frame, taken by the clock's next update
bool g_skipping;
DWORD g_since, g_lastActing, g_heldSince;  // 0 = not
bool g_released;                     // the key was up since the cutscene began: a jump into it does not count as holding

struct Array { uint8_t** data; uint32_t packed; uint32_t size() const { return packed & 0x3fff; } };
Array& At(uint8_t* o, int off) { return *(Array*)(o + off); }
int State(const uint8_t* clip) { return clip[0x51] & 7; }
bool IsA(void* o, uint32_t cls) {
  auto* d = ((ClassDesc*(__thiscall*)(void*))(*(void***)o)[5])(o);
  for (; d; d = d->parent) if (d->id == cls) return true;
  return false;
}

// Actors: scene +0x1c; an actor's clips: +0xc.
bool MovesPrince(uint8_t* scene) {
  bool acts = false;
  for (uint32_t i = 0; i < At(scene, 0x1c).size(); i++) {
    uint8_t* actor = At(scene, 0x1c).data[i];
    bool player = IsA(actor, kPlayerActor);
    for (uint32_t k = 0; k < At(actor, 0xc).size(); k++) {
      uint8_t* clip = At(actor, 0xc).data[k];
      if (State(clip) != kRunning) continue;
      if (IsA(clip, kCreditsClip)) return false;
      acts |= player && IsA(clip, kActingClip);
    }
  }
  return acts;
}

bool IsSpeech(uint32_t sound) {  // has a subtitle
  static struct { uint32_t sound; bool speech; } seen[64];
  static uint32_t n;
  for (auto& s : seen) if (s.sound == sound) return s.speech;
  uint32_t str = ~0u, kind = 6;
  uint8_t flag = 0;
  auto* mgr = *(void**)Sym("g_OasisMgr");
  if (mgr) ((void(__thiscall*)(void*, uint32_t, uint32_t*, uint8_t*, uint32_t*))Sym("OasisMgr_Find"))(mgr, sound, &str, &flag, &kind);
  seen[n++ % 64] = {sound, str != ~0u};
  return str != ~0u;
}
// Sounds play in real time: speech would go on into the game, and a SoundPlayClip without +0xc6 keeps the scene waiting for its sound (+0x84).
// The others stay, music may be meant to go on. The manager's list +0x28, lock *(+0): {.., +4 sound, +8 -1 = over, +0xc emitter, +0x14 handle}.
void* g_waiting[16];  // of this frame's scenes
int g_waits;
void NoteWaiting(uint8_t* scene) {
  for (uint32_t i = 0; i < At(scene, 0x1c).size(); i++) {
    uint8_t* actor = At(scene, 0x1c).data[i];
    for (uint32_t k = 0; k < At(actor, 0xc).size(); k++) {
      uint8_t* clip = At(actor, 0xc).data[k];
      if (State(clip) == kRunning && IsA(clip, kSoundPlayClip) && !clip[0xc6] && g_waits < 16) g_waiting[g_waits++] = clip + 0x84;
    }
  }
}
int g_stopped, g_removed;  // for the log
// Subtitles have a queue of their own: each stays for its sound's length in real time, and what the game does when it cuts speech off (0x7C5770)
// only shortens them to the time for reading. So the waiting ones are marked as done; the widget's next update (0x7C35F0) removes those and hides
// the box. Widget: subtitle page +0xb4; its ring: +0x54 first, +0x58 end, +0x5c entries of 0x24 bytes, +0x60 capacity. Entry: +0 0 waits, 1 shown, 2 done.
void ClearSubtitles() {
  auto* pages = *(void**)Sym("g_MenuMgrPtr");
  auto* page = pages ? ((uint8_t*(__thiscall*)(void*, uint32_t))Sym("MenuFindHandler"))(pages, 0x71665929) : nullptr;
  auto* w = page ? *(uint8_t**)(page + 0xb4) : nullptr;
  if (!w) return;
  uint32_t i = *(uint32_t*)(w + 0x54), end = *(uint32_t*)(w + 0x58), cap = *(uint32_t*)(w + 0x60), n = 0;
  auto* entries = *(uint8_t**)(w + 0x5c);
  if (!entries || !cap) return;
  for (i %= cap, end %= cap; i != end; i = (i + 1) % cap, n++) *(uint32_t*)(entries + i * 0x24) = 2;
  g_removed += n;
}
void StopSounds() {
  auto* mgr = *(uint8_t**)Sym("g_SoundMgrPtr");
  if (!mgr) return;
  auto* lock = *(CRITICAL_SECTION**)mgr;
  struct { uint32_t sound, emitter; } stop[32];
  int n = 0;
  EnterCriticalSection(lock);
  for (uint32_t i = 0; i < At(mgr, 0x28).size() && n < 32; i++) {
    auto* e = (uint32_t*)At(mgr, 0x28).data[i];
    if (e[2] == ~0u) continue;
    bool waited = false;
    for (int k = 0; k < g_waits; k++) waited |= g_waiting[k] == (void*)(uintptr_t)e[5];
    if (waited || IsSpeech(e[1])) stop[n++] = {e[1], e[3]};
  }
  LeaveCriticalSection(lock);
  for (int i = 0; i < n; i++) ((void(__thiscall*)(void*, uint32_t, uint32_t, float))Sym("SoundMgr_Stop"))(mgr, stop[i].sound, stop[i].emitter, 0);
  g_stopped += n;
  if (n) ClearSubtitles();
}

typedef void(__thiscall* UpdateFn)(uint8_t* scene);
UpdateFn g_update;
void __fastcall UpdateHook(uint8_t* scene, void*) {
  if (g_testScene) {
    if (!g_firstUpdate) g_firstUpdate = GetTickCount();
    if (GetTickCount() - g_firstUpdate > g_testSceneAt && DuelObjId(*(void**)(scene + 8)) == g_testScene) {
      Log("test: scene of %08x started, was in state %d", g_testScene, *(int*)(scene + 0x68));
      g_testScene = 0;
      ((void(__thiscall*)(void*, int))Sym("Scene_SetState"))(scene, 2);
    }
  }
  int before = *(int*)(scene + 0x68);
  g_update(scene);
  if (!scene[0x7a]) return;
  int now = *(int*)(scene + 0x68);
  if (now != before && (now >= kPlaying || before == kPlaying)) Log("cutscene %08x: state %d -> %d", DuelObjId(*(void**)(scene + 8)), before, now);
  if (now != kPlaying) return;
  if (MovesPrince(scene)) g_acting = true;
  if (g_skipping) NoteWaiting(scene);
}

bool KeyHeld() {
  if (g_testAfter >= 0) return GetTickCount() - g_since >= (DWORD)g_testAfter;
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  if (pid != GetCurrentProcessId()) return false;
  if (g_key && GetAsyncKeyState(g_key) < 0) return true;
  for (int i = 0; i < 4; i++) {  // the game's button 0 (A); device 0 has the keyboard as well
    int32_t dev[5] = {0, 0, 0, 0, i};
    if (((uint32_t(__thiscall*)(void*, int, int))Sym("Input_Held"))(dev, 0, 0) & 0xff) return true;
  }
  return false;
}

// +0x1c = the game's normal speed (1). The slow motions and pauses in the list at +0x10 still win, the lowest speed counts.
// Once a frame, before the frame's time is set.
typedef void(__thiscall* ClockFn)(uint8_t* time);
ClockFn g_clock;
void __fastcall ClockHook(uint8_t* time, void*) {
  static LARGE_INTEGER last, freq;
  LARGE_INTEGER qpc;
  if (!freq.QuadPart) QueryPerformanceFrequency(&freq);
  QueryPerformanceCounter(&qpc);
  float real = (float)(qpc.QuadPart - last.QuadPart) / freq.QuadPart;
  last = qpc;

  bool acting = g_acting;
  g_acting = false;
  DWORD now = GetTickCount() | 1;
  if (acting) {
    if (!g_since) { g_since = now; g_released = false; }
    g_lastActing = now;
  } else if (g_since && now - g_lastActing > kGapMs) {  // shorter gaps are changes of checkpoint
    if (g_skipping) Log("cutscene: skipped, normal speed (%d sounds stopped, %d subtitles removed)", g_stopped, g_removed);
    g_since = g_heldSince = 0;
    g_skipping = false;
  }
  if (g_since && !g_skipping) {
    if (!KeyHeld()) { g_released = true; g_heldSince = 0; }
    else if (g_released || g_testAfter >= 0) {
      if (!g_heldSince) g_heldSince = now;
      if (now - g_heldSince >= kHoldMs) { g_skipping = true; g_stopped = g_removed = 0; Log("cutscene: skipping after %.1f s", (now - g_since) / 1000.0); }
    }
  }
  static bool wasActing;
  if (g_skipping && (acting || wasActing)) StopSounds();  // once more after the end; what the fight says then is not touched
  if (g_skipping && wasActing && !acting) ClearSubtitles();  // also those whose sound had already ended
  wasActing = acting;
  g_waits = 0;
  auto& speed = *(float*)(time + 0x1c);
  float normal = speed;
  if (g_skipping && acting && real > 0) {
    float s = kMaxStep / real;
    speed = normal * (s > kSpeed ? kSpeed : s < 1 ? 1 : s);
  }
  g_clock(time);
  speed = normal;
}

int KeyCode(const char* name) {  // 0 = unknown
  static const struct { const char* name; int vk; } kNames[] = {{"Space", VK_SPACE}, {"Enter", VK_RETURN}, {"Tab", VK_TAB}, {"Backspace", VK_BACK},
    {"Shift", VK_SHIFT}, {"Ctrl", VK_CONTROL}, {"Delete", VK_DELETE}, {"End", VK_END}};
  for (auto& k : kNames) if (!_stricmp(name, k.name)) return k.vk;
  if (name[0] && !name[1]) {
    int c = name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 : name[0];
    return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ? c : 0;
  }
  int f = (name[0] == 'F' || name[0] == 'f') ? atoi(name + 1) : 0;
  return f >= 1 && f <= 12 ? VK_F1 + f - 1 : 0;
}

}  // namespace

void InstallCutsceneSkip() {
  char v[32];
  if (GetEnvironmentVariableA("REPOP_TEST_SKIP", v, sizeof v)) g_testAfter = atoi(v);
  if (GetEnvironmentVariableA("REPOP_TEST_SCENE", v, sizeof v)) {
    char* colon = strchr(v, ':');
    if (colon) { g_testSceneAt = (DWORD)(atof(v) * 1000); g_testScene = strtoul(colon + 1, nullptr, 16); }
  }
  bool on = ConfigOn("Cutscenes", "HoldToSkip");
  if (!on && g_testAfter < 0 && !g_testScene) return;
  ConfigText("Cutscenes", "SkipKey", v, sizeof v);
  if (v[0] && !(g_key = KeyCode(v))) { g_key = VK_SPACE; Log("cutscene: SkipKey=%s is not known, Space is used", v); }
  static const uint8_t kUpdate[] = {0x56, 0x8B, 0xF1, 0xF7, 0x46, 0x14, 0xFF, 0x3F, 0x00, 0x00};  // push esi; mov esi, ecx; test [esi+0x14], 0x3fff
  g_update = (UpdateFn)Detour(Sym("Scene_Update"), (void*)&UpdateHook, sizeof kUpdate, kUpdate);
  if (g_update && (on || g_testAfter >= 0)) g_clock = (ClockFn)RedirectCall(Sym("TimeMgr_UpdateCall"), (void*)&ClockHook);
  Log("cutscene hooks: %s, key %02x", g_update && (g_clock || !on) ? "ok" : "FAIL", g_key);
}
