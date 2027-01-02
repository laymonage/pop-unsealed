// Skip a cutscene by holding a key (unsealed.ini [Cutscenes] HoldToSkip, SkipKey). Our own addition, neither game has it.
//
// A cutscene is a Scene (class 18b8c0de) with +0x7a set. Everything that has to happen in it or after it (start of the fight, spawns, positions,
// autosaves, credits) is a clip on its timeline, and a scene often contains the intro, the fight and the outro. The engine's own ways to
// cut one short leave clips out: 0x8B4420 drops the rest and its consequence, 0x8D7AD0 (jump to a checkpoint) the clips in between. So nothing is
// cut here: the game's clock runs faster, and only while the scene moves the Prince (an ActingClip of its PlayerActor runs) or shows a shot of
// somebody else (see IsShot), i.e. never in the fight.
#include "extras/cutscene.h"
#include "core/config.h"
#include "fight/duel.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/routelog.h"
#include "core/testinput.h"
#include <windows.h>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace {

constexpr uint32_t kPlayerActor = 0xfc17d602, kActingClip = 0xf4928ee7, kSoundPlayClip = 0xa22a1bcd, kCreditsClip = 0x1883c49f,
                   kVideoClip = 0x3811e504, kCameraClip = 0x81910168;
constexpr int kPlaying = 3;   // Scene +0x68
constexpr int kRunning = 2;   // Clip +0x51 & 7; from 3 on it has ended
constexpr float kSpeed = 60;  // at most
// Game seconds in one frame: 60 times from 120 fps on, 30 times at 60 fps. An animation ends about one step early and the rest of its part of the
// scene then runs at normal speed: with 1 s that rest was seen for up to 1 s and the end of the last fight took longer, not shorter.
constexpr float kMaxStep = 0.5f;
constexpr DWORD kHoldMs = 500, kGapMs = 300;

int g_key = VK_SPACE;
int g_testAfter = -1;  // UNSEALED_TEST_SKIP=ms: as if the key was held from that long after a cutscene's start
uint32_t g_testScene;
ULONGLONG g_lastPlayed;  // tick count of the last frame with a cutscene, for UNSEALED_TEST_TELEPORT
ULONGLONG g_lastActs;
DWORD g_testSceneAt, g_firstUpdate;  // UNSEALED_TEST_SCENE=seconds:entity: start that entity's scene

bool g_testClips;  // UNSEALED_TEST_CLIPS=1: log the clips of the cutscenes as they start and end

bool g_acting;   // set by the scenes' updates of this frame, taken by the clock's next update
bool g_playing;  // the same for a cutscene in state 3, acting or not
bool g_carry;    // the key is still held from the skip of an earlier part of the scene: go on without a new hold
bool g_skipping;
float g_realStep;                          // seconds of this frame without the skip, 0 = it runs at normal speed
DWORD g_since, g_lastActing, g_heldSince;  // 0 = not
bool g_released;                           // the key was up since the cutscene began: a jump into it does not count as holding

struct Array {
  uint8_t** data;
  uint32_t packed;
  uint32_t size() const { return packed & 0x3fff; }
};
Array& At(uint8_t* o, int off) { return *(Array*)(o + off); }
int State(const uint8_t* clip) { return clip[0x51] & 7; }
bool IsA(void* o, uint32_t cls) {
  auto* d = ((ClassDesc * (__thiscall*)(void*))(*(void***)o)[5])(o);
  for (; d; d = d->parent)
    if (d->id == cls) return true;
  return false;
}

// A shot without the Prince: the checkpoint that starts the ActingClip also cuts to a camera of its own. Elika and enemies act during fights as
// well, but in no scene of either game together with a CameraClip (tools/research/list_cutscenes.py). The CameraClip itself ends at once.
// Checkpoints: the first is part of the scene (+0x3c), next +0xc, clips it starts +0x18.
bool IsShot(uint8_t* scene, const uint8_t* acting) {
  for (uint8_t* cp = scene + 0x3c; cp; cp = *(uint8_t**)(cp + 0xc)) {
    Array& starts = At(cp, 0x18);
    bool here = false, camera = false;
    for (uint32_t i = 0; i < starts.size(); i++) {
      uint8_t* clip = starts.data[i];
      if (!clip) continue;
      here |= clip == acting;
      camera |= IsA(clip, kCameraClip);
    }
    if (here) return camera;
  }
  return false;
}

// Actors: scene +0x1c; an actor's clips: +0xc.
bool IsActing(uint8_t* scene) {
  bool acts = false;
  for (uint32_t i = 0; i < At(scene, 0x1c).size(); i++) {
    uint8_t* actor = At(scene, 0x1c).data[i];
    bool player = IsA(actor, kPlayerActor);
    for (uint32_t k = 0; k < At(actor, 0xc).size(); k++) {
      uint8_t* clip = At(actor, 0xc).data[k];
      if (State(clip) != kRunning) continue;
      if (IsA(clip, kCreditsClip)) return false;
      if (!acts && IsA(clip, kActingClip)) acts = player || IsShot(scene, clip);
    }
  }
  return acts;
}

bool IsSpeech(uint32_t sound) {  // has a subtitle
  static struct {
    uint32_t sound;
    bool speech;
  } seen[64];
  static uint32_t n;
  for (auto& s : seen)
    if (s.sound == sound) return s.speech;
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
// A line that begins during the skip would still be seen for a moment, with the text of the line before it. With +0x68 = 0 (subtitles are switched off)
// the widget's update empties the queue, the text and the box by itself: so they are off while it is fast.
bool g_noSubtitles;
typedef bool(__thiscall* SubtitlesFn)(uint8_t* widget, void* a, void* b);
SubtitlesFn g_subtitles;
bool __fastcall SubtitlesHook(uint8_t* widget, void*, void* a, void* b) {
  uint8_t on = widget[0x68];
  if (g_noSubtitles) widget[0x68] = 0;
  bool r = g_subtitles(widget, a, b);
  widget[0x68] = on;
  return r;
}
void StopSounds() {
  auto* mgr = *(uint8_t**)Sym("g_SoundMgrPtr");
  if (!mgr) return;
  auto* lock = *(CRITICAL_SECTION**)mgr;
  struct {
    uint32_t sound, emitter;
  } stop[32];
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
  for (int i = 0; i < n; i++)
    ((void(__thiscall*)(void*, uint32_t, uint32_t, float))Sym("SoundMgr_Stop"))(mgr, stop[i].sound, stop[i].emitter, 0);
  g_stopped += n;
  if (n) ClearSubtitles();
}

// A VideoClip (3811e504) plays a movie in real time (+0xa0). When a movie is over or was stopped, the engine's own callback (0x93A0A0) ends the
// clip (state 4) and starts its consequence. The part of the scene that the movie belongs to still lasts as long as it would have (a blank picture
// in the opening of the main game), then the clip goes to state 5. That rest counts as part of the video.
uint8_t *g_stoppedVideo, *g_stoppedIn;  // the clip and its scene
bool Video(uint8_t* scene, bool stop) {
  bool plays = false;
  for (uint32_t i = 0; i < At(scene, 0x1c).size(); i++) {
    uint8_t* actor = At(scene, 0x1c).data[i];
    for (uint32_t k = 0; k < At(actor, 0xc).size(); k++) {
      uint8_t* clip = At(actor, 0xc).data[k];
      if (clip == g_stoppedVideo) {
        if (State(clip) == kRunning || State(clip) == kRunning + 2) plays = true;
        else g_stoppedVideo = nullptr;
        continue;
      }
      if (State(clip) != kRunning || !IsA(clip, kVideoClip)) continue;
      plays = true;
      void* movie = *(void**)(clip + 0xa0);
      if (!stop || !movie) continue;
      g_stoppedVideo = clip;
      g_stoppedIn = scene;
      ((void(__stdcall*)(void*))Sym("Movie_Stop"))(movie);
      Log("cutscene: video stopped");
    }
  }
  return plays;
}
void LogClips(uint8_t* scene) {
  static struct {
    uint8_t* clip;
    int state;
  } seen[1024];
  static int n;
  for (uint32_t i = 0; i < At(scene, 0x1c).size(); i++) {
    uint8_t* actor = At(scene, 0x1c).data[i];
    for (uint32_t k = 0; k < At(actor, 0xc).size(); k++) {
      uint8_t* clip = At(actor, 0xc).data[k];
      int j = 0;
      while (j < n && seen[j].clip != clip) j++;
      if (j == n) {
        if (n == 1024) return;
        seen[n++] = {clip, 0};
      }
      if (seen[j].state == State(clip)) continue;
      auto id = [](void* o) { return ((ClassDesc * (__thiscall*)(void*))(*(void***)o)[5])(o)->id; };
      Log("clip %p class %08x actor %u (%08x): state %d -> %d, t %.2f / %.2f %.2f %.2f", clip, id(clip), i, id(actor), seen[j].state,
          State(clip), *(float*)(clip + 0x4c), *(float*)(clip + 0x58), *(float*)(clip + 0x5c), *(float*)(clip + 0x60));
      seen[j].state = State(clip);
    }
  }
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
  bool moved = g_realStep > 0 && scene[0x7a] && before == kPlaying && IsActing(scene);
  g_update(scene);
  int now = *(int*)(scene + 0x68);
  // The scene lets go of the Prince: the rest of this frame, his fall too, takes normal time. In one step of 0.5 s he fell through the floor.
  if (moved && !(now == kPlaying && IsActing(scene))) {
    ((void(__cdecl*)(float))Sym("Engine_SetFrameTime"))(g_realStep);
    g_realStep = 0;
  }
  if (now != before && RouteOn()) {
    ReplayScene(DuelObjId(*(void**)(scene + 8)), now);
    RouteEvent("scene", "%08x\t%d\t%d\t%s", DuelObjId(*(void**)(scene + 8)), before, now, scene[0x7a] ? "cutscene" : "-");
  }
  if (!scene[0x7a]) return;
  if (now != before && (now >= kPlaying || before == kPlaying))
    Log("cutscene %08x: state %d -> %d", DuelObjId(*(void**)(scene + 8)), before, now);
  if (g_testClips) LogClips(scene);
  if (now != kPlaying) {
    if (scene == g_stoppedIn) g_stoppedVideo = nullptr;
    return;
  }
  g_playing = true;
  g_lastPlayed = GetTickCount64();
  if (Video(scene, g_skipping) || IsActing(scene)) g_acting = true, g_lastActs = g_lastPlayed;
  if (g_skipping) NoteWaiting(scene);
}

bool KeyHeld() {
  if (g_testAfter >= 0) return g_carry || GetTickCount() - g_since >= (DWORD)g_testAfter;
  if (!GameHasFocus()) return false;
  if (g_key && KeyDown(g_key)) return true;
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
  if (g_carry && (!g_playing || !KeyHeld())) g_carry = false;
  g_playing = false;
  if (acting) {
    if (!g_since) {
      g_since = now;
      g_released = g_carry;
      if (g_carry) g_heldSince = now - kHoldMs;
    }
    g_lastActing = now;
  } else if (g_since && now - g_lastActing > kGapMs) {  // shorter gaps are changes of checkpoint
    if (g_skipping) Log("cutscene: skipped, normal speed (%d sounds stopped, %d subtitles removed)", g_stopped, g_removed);
    g_carry = g_skipping;
    g_since = g_heldSince = 0;
    g_skipping = false;
  }
  if (g_since && !g_skipping) {
    if (!KeyHeld()) {
      g_released = true;
      g_heldSince = 0;
    } else if (g_released || g_testAfter >= 0) {
      if (!g_heldSince) g_heldSince = now;
      if (now - g_heldSince >= kHoldMs || g_testAfter >= 0) {
        g_skipping = true;
        g_stopped = g_removed = 0;
        Log("cutscene: skipping after %.1f s", (now - g_since) / 1000.0);
      }
    }
  }
  static bool wasActing;
  if (g_skipping && (acting || wasActing)) StopSounds();     // once more after the end; what the fight says then is not touched
  if (g_skipping && wasActing && !acting) ClearSubtitles();  // also those whose sound had already ended
  g_noSubtitles = g_skipping && (acting || wasActing);
  wasActing = acting;
  g_waits = 0;
  auto& speed = *(float*)(time + 0x1c);
  float normal = speed;
  g_realStep = 0;
  if (g_skipping && acting && real > 0) {
    float s = kMaxStep / real;
    speed = normal * (s > kSpeed ? kSpeed : s < 1 ? 1 : s);
    g_realStep = normal * (real < 1 / 15.f ? real : 1 / 15.f);  // the clock counts no more than 1/15 s either
  }
  g_clock(time);
  speed = normal;
}

}  // namespace

ULONGLONG CutsceneLastActed() { return g_lastActs; }
ULONGLONG CutsceneLastPlayed() { return g_lastPlayed; }
void CutsceneTestStart(uint32_t entity) {
  g_testScene = entity;
  g_testSceneAt = 0;
}

// The Ubisoft logo is a movie the game plays before anything else and waits for (0x93D490). If its file is missing, the game goes on at once: so
// it is given a name that does not exist. (0x928FA0 makes the name: Videos/<language>/Ubi_Logo.bik or /Ubi_Logo.bik.)
typedef char**(__thiscall* LogoNameFn)(void* host, char** out);
LogoNameFn g_logoName;
char** __fastcall LogoNameHook(void* host, void*, char** out) {
  char** r = g_logoName(host, out);
  if (*r) {
    size_t n = strlen(*r);
    if (n) (*r)[n - 1] = '_';
  }  // .bi_
  Log("startup: Ubisoft logo skipped");
  return r;
}

// A key or button during the logo ends it (0x90E9D0, every frame): the game tells the logo's movie to stop. But the player deletes a movie that is over
// (0x4548F0; one without a file at once), and the game only forgets it when it handles the movie's last event, a little later. A press in between made it
// write into freed memory, and the start hung with a black picture. So the movie is only told to stop while it is still in the player's list, from which
// it is deleted under the same lock.
struct MoviePlayer {
  void* vtable;
  CRITICAL_SECTION* lock;
  uint8_t pad[0x20 - 8];
  Array movies;
};
static_assert(offsetof(MoviePlayer, movies) == 0x20);
typedef void(__thiscall* StopMovieFn)(MoviePlayer*, void* movie);
StopMovieFn g_stopLogo;
void __fastcall StopLogoHook(MoviePlayer* player, void*, void* movie) {
  bool there = false;
  EnterCriticalSection(player->lock);
  for (uint32_t i = 0; i < player->movies.size(); i++) there |= player->movies.data[i] == movie;
  if (there) g_stopLogo(player, movie);
  LeaveCriticalSection(player->lock);
  Log("startup: key or button at the logo, %s", there ? "stopped" : "it was over already");
}

void InstallCutsceneSkip() {
  char v[32];
  g_stopLogo = (StopMovieFn)RedirectCall(Sym("Logo_StopCall"), (void*)&StopLogoHook);
  if (!g_stopLogo) Log("startup: fix for a key at the end of the logo FAILED");
  if (ConfigOn("Startup", "SkipLogo")) {
    g_logoName = (LogoNameFn)RedirectCall(Sym("LogoName_Call"), (void*)&LogoNameHook);
    if (!g_logoName) Log("startup: SkipLogo FAIL");
  }
  if (GetEnvironmentVariableA("UNSEALED_TEST_SKIP", v, sizeof v)) g_testAfter = atoi(v);
  g_testClips = GetEnvironmentVariableA("UNSEALED_TEST_CLIPS", v, sizeof v) != 0;
  if (GetEnvironmentVariableA("UNSEALED_TEST_SCENE", v, sizeof v)) {
    char* colon = strchr(v, ':');
    if (colon) {
      g_testSceneAt = (DWORD)(atof(v) * 1000);
      g_testScene = strtoul(colon + 1, nullptr, 16);
    }
  }
  char stops[256];
  uint32_t n = GetEnvironmentVariableA("UNSEALED_TEST_TELEPORT", stops, sizeof stops);
  bool testStops = n && n < sizeof stops && strpbrk(stops, "+!");  // they need to know about scenes
  bool on = ConfigOn("Cutscenes", "HoldToSkip");
  if (!on && g_testAfter < 0 && !g_testScene && !g_testClips && !testStops && !RouteOn()) return;
  ConfigText("Cutscenes", "SkipKey", v, sizeof v);
  if (v[0] && !(g_key = KeyCode(v))) {
    g_key = VK_SPACE;
    Log("cutscene: SkipKey=%s is not known, Space is used", v);
  }
  static const uint8_t kUpdate[] = {0x56, 0x8B, 0xF1, 0xF7, 0x46,
                                    0x14, 0xFF, 0x3F, 0x00, 0x00};  // push esi; mov esi, ecx; test [esi+0x14], 0x3fff
  g_update = (UpdateFn)Detour(Sym("Scene_Update"), (void*)&UpdateHook, sizeof kUpdate, kUpdate);
  if (g_update && (on || g_testAfter >= 0)) g_clock = (ClockFn)RedirectCall(Sym("TimeMgr_UpdateCall"), (void*)&ClockHook);
  static const uint8_t kSubtitles[] = {0x57, 0x8B, 0xF9, 0x80, 0x7F, 0x68, 0x00};  // push edi; mov edi, ecx; cmp byte [edi+0x68], 0
  if (g_clock) g_subtitles = (SubtitlesFn)Detour(Sym("Subtitles_Update"), (void*)&SubtitlesHook, sizeof kSubtitles, kSubtitles);
  Log("cutscene hooks: %s, key %02x", g_update && (g_clock || !on) && (g_subtitles || !g_clock) ? "ok" : "FAIL", g_key);
}
