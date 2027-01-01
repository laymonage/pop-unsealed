// Tests only: UNSEALED_TEST_REPLAY=file plays a recorded way back (routelog.cpp records it, tools/route.py writes the file: one "x y z kind" per
// line). Kinds:
//   0  on solid ground: he moves there at UNSEALED_TEST_REPLAYSPEED m/s (10), and so passes through the triggers on it
//   1  the same, and there he stands until a fight or a scene starts, which one did in the recording
//   2  between two platforms: he is put there and held for half a second, long enough for a trigger
//   3  on the next platform: he is put there and let go, so that the game has him standing again
//   5, 6, 7  he pulls a ring, turns a crank, or uses an energize plate there (routehands.cpp); behind the kind come the direction he looks in, the middle, and the turn
//   8  he stands there until the scene behind the kind is ready to start: it became ready while he was there, and further on is its trigger
//   4  he walked there while a scene was running: only then, otherwise it is left out
// While the game moves him itself (fight, scene, rescue) or shows a message it waits, then it goes on to the next place, after a rescue a few places
// farther. The test presses the buttons meanwhile. It starts once the saved game has put him somewhere else than behind the main menu. That is the last
// checkpoint, not the place of saving.
#include "core/routelog.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/testinput.h"
#include "extras/cutscene.h"
#include "fight/duel.h"
#include "fight/fighters.h"
#include "trainer/controls.h"
#include "trainer/trainer.h"
#include <windows.h>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>
#include <vector>

namespace {

struct Place {
  float x, y, z;
  int kind;
  float facing, cx, cy, turn;
  unsigned scene;
};
std::vector<Place> g_way;
std::vector<std::pair<unsigned, int>> g_scenes;  // id, state (1 = ready)
size_t g_next;
float g_speed = 10;
bool g_started, g_done;
volatile ULONGLONG g_loading;                 // when the game asked for a part of the map
constexpr ULONGLONG kLoading = 5000;          // ms to load it. A guess, long enough in the runs so far
constexpr float kLoaded = 5;                  // m: the saved game has put him somewhere else
constexpr ULONGLONG kHop = 500, kLand = 700;  // ms; 0.4 s was too quick for some triggers (notes/testing.md)
constexpr float kMovedBy = 5;                 // m, by a scene
constexpr ULONGLONG kMissed = 4000;           // ms without anything in a scene that runs
constexpr ULONGLONG kStuck = 20000;           // ms without reaching a place
constexpr ULONGLONG kHangs = 25000;           // ms on a swing bar
constexpr ULONGLONG kFightWait = 12000;       // ms for a fight to start
constexpr ULONGLONG kReadyWait = 45000;       // ms for a scene to become ready
constexpr ULONGLONG kSettle = 3000;           // ms after loading
constexpr ULONGLONG kEnd =
    8000;  // ms at the end without a fight or a scene: one can start a few seconds after the last (4 s in the Ballroom)
constexpr uint64_t kSecond = 30000;  // game clock

float Distance(const float* p, const Place& q) {
  float x = p[0] - q.x, y = p[1] - q.y, z = p[2] - q.z;
  return sqrtf(x * x + y * y + z * z);
}

bool Walks(int kind) { return kind < 2 || kind == 4; }

void Hold(uint8_t* e, const float* at) {
  alignas(16) float to[4] = {at[0], at[1], at[2], 1};
  uint8_t* body = fighters::Body(e);
  memset(body + 0x590, 0, 16);  // velocity
  body[0x5d0] = 1;
  MoveEntity(e, to);
}

// He grabs ledges, bars, and beams on the way and then stays in that state wherever he is moved: the camera stays behind, and triggers do not work.
// The right mouse button makes him let go (seen at a ledge). Not in a fight, where it is the guard.
void LetGo(uint8_t* e, bool free) {
  static bool down;
  static ULONGLONG next;
  ULONGLONG now = TestClock();
  if (now < next) return;
  int mode = PrinceMoveMode(e);
  bool holds = mode == 9 || mode == 12 || mode == 13 || mode == 33 || mode == 35;
  if (!down && !(free && holds)) return;
  down = !down;
  TestButton(1, down);
  next = now + (down ? 150 : 350);
  static int told;
  if (down && told++ < 100) Log("replay: he holds on (mode %d), right button", mode);
}

bool WalksInScene() {
  for (size_t i = g_next; i < g_way.size() && i < g_next + 12; i++)
    if (g_way[i].kind == 4) return true;
  return false;
}

void ReplayTick() {
  static uint64_t last;
  static ULONGLONG since;  // loaded, or at the last place
  static const char* waits;
  static bool resumed;     // after a pause
  static size_t held;      // the place behind the one where he waits for a fight
  static ULONGLONG until;  // he waits for it
  if (g_done) return;
  uint8_t* e = PrinceEntity();
  if (!e) return;
  // A message (a fresco was found) pauses the game until Space is pressed, and Space counts only after a moment: the test taps it while this waits.
  // The game clock stands still meanwhile.
  static bool paused;
  if (GamePaused() != paused) {
    paused = !paused;
    if (g_started)
      Log("replay: %s a message or a pause, place %u of %u", paused ? "waits for" : "goes on after", (unsigned)g_next,
          (unsigned)g_way.size());
    if (!paused) resumed = true, waits = nullptr;  // says again what he waits for: the test presses the attack buttons by the last line
  }
  if (paused) return;
  uint64_t clock = *(uint64_t*)Sym("g_GameClock");
  if (clock == last) return;
  float seconds = clock > last && clock - last < kSecond / 10 ? (clock - last) / (float)kSecond : 0;
  last = clock;
  auto* p = (float*)(e + 0x40);
  ULONGLONG now = TestClock(), real = GetTickCount64();  // the game can run faster, loading does not
  const char* why = GameMovesHim(e);
  // Some scenes run while he can walk, until he comes to the next trigger: then he goes on if the way has places of kind 4.
  bool playing = real - CutsceneLastPlayed() < 500;
  // Nothing happens in the scene and a fight is next: he stands beside the trigger that it waits for, so he goes to where the fight began.
  static ULONGLONG idle;
  bool still = playing && real - CutsceneLastActed() > 1000 && *(int*)(*(uint8_t**)Sym("g_DuelMgrPtr") + 0x34) != 0;
  if (!still || why) idle = real;
  bool missed = real - idle > kMissed && g_next < g_way.size() && g_way[g_next].kind == 1 && Distance(p, g_way[g_next]) < 6;
  if (!why && playing && !missed && (real - CutsceneLastActed() < 1000 || !WalksInScene())) why = "a cutscene";
  if (!playing)
    while (g_started && g_next < g_way.size() && g_way[g_next].kind == 4) g_next++;
  if (!g_started) {
    static Place menu;  // where he stands behind the main menu
    static bool seen;
    if (!seen) menu = {p[0], p[1], p[2], 0};
    seen = true;
    if (why || Distance(p, menu) < kLoaded) {
      since = 0;
      return;
    }
    if (!since) since = now;
    if (now - since < kSettle) return;
    g_started = true;
    since = 0;
    Log("replay: starts at %.1f %.1f %.1f", p[0], p[1], p[2]);
  }
  static int holding;  // the movement mode, and where it began
  static float grabbed[3];
  if (int mode = PrinceMoveMode(e); mode != holding) holding = mode, memcpy(grabbed, p, sizeof grabbed);
  bool hands = g_next < g_way.size() && g_way[g_next].kind >= 5 && g_way[g_next].kind <= 7;
  if (hands && why && !strcmp(why, "a scene") && PrinceMoveMode(e) == 34) why = nullptr;  // only the camera at a crank
  if (hands && why) HandsPause();
  LetGo(e, hands ? !why && !HandsBusy() : !why || !strcmp(why, "a cutscene"));
  if (why != waits)
    Log("replay: %s %s, place %u of %u", why ? "waits for" : "goes on after", why ? why : waits, (unsigned)g_next, (unsigned)g_way.size());
  // A scene has put him somewhere else, and the way leads there later: on from there, not back to where the fight was.
  static float from[3];  // where he began to wait
  if (why && !waits) memcpy(from, p, sizeof from);
  if (!why && waits && strcmp(waits, "a rescue") && Distance(from, Place{p[0], p[1], p[2]}) > kMovedBy)
    for (size_t i = g_next; i < g_way.size() && g_way[i].kind < 5; i++)
      if (Distance(p, g_way[i]) < 3) {
        if (i > g_next) Log("replay: a scene has put him at place %u", (unsigned)i);
        held = g_next = i;
        break;
      }
  waits = why;
  // Our own place: ledges, bars, and beams hold him and pull him back in each frame. (Noclip goes on from where he is if that is over 3 m away; at a
  // swing bar that never ends.)
  static float at[3];
  static bool have;
  static size_t reached;
  static ULONGLONG progress;
  static bool rescued;
  static size_t caught, skip = 2;  // places
  static int before;               // movement mode in front of the rescue
  static float beforeAt[3];
  if (why && !strcmp(why, "a rescue")) {
    if (!rescued)
      Log("replay: saved by Elika at %.1f %.1f %.1f, before that mode %d (4 on the ground, 8 in the air)", beforeAt[0], beforeAt[1],
          beforeAt[2], before);
    rescued = true;
  } else if (!why && !rescued) before = PrinceMoveMode(e), memcpy(beforeAt, p, sizeof beforeAt);
  if (resumed || why || !progress || g_next != reached) reached = g_next, progress = real;
  resumed = false;
  if (real - progress > kStuck) {
    g_done = true;
    Log("replay: STUCK at %.1f %.1f %.1f, place %u of %u", p[0], p[1], p[2], (unsigned)g_next, (unsigned)g_way.size());
    return;
  }
  if (why) {
    since = until = 0;
    have = false;
    return;
  }
  if (fabsf(p[0]) + fabsf(p[1]) + fabsf(p[2]) < 1) {  // only the credits put him there
    g_done = true;
    Log("replay: done, the Epilogue is over, place %u of %u", (unsigned)g_next, (unsigned)g_way.size());
    return;
  }
  if (rescued) {  // he would run into the same goo again: put him behind it, farther each time
    rescued = false;
    if (g_next >= g_way.size()) {  // the way can end in the air: he fell from the last place, there is nothing left to do
      g_done = true;
      Log("replay: done, saved at the end, at %.1f %.1f %.1f", p[0], p[1], p[2]);
      return;
    }
    static size_t again;
    static int tries;
    if (hands && (again != g_next || tries < 2)) {  // he fell while he used something: once more
      tries = again == g_next ? tries + 1 : 1;
      again = g_next;
      return;
    }
    // In the air, or put down in a shaft: he would only be saved there again. On the next platform he goes on.
    // Saved while he landed: the same platform once more, there can be something to do on it.
    static size_t landed;
    size_t solid = g_next;
    if (g_next && g_way[g_next - 1].kind == 3 && landed != g_next && Distance(beforeAt, g_way[g_next - 1]) < 2) landed = g_next, solid--;
    while (solid < g_way.size() && g_way[solid].kind != 3) solid++;
    if (before == 8 && solid < g_way.size()) {
      g_next = caught = solid;
      have = false;
      HandsOver();
      Log("replay: goes on at the next platform, place %u", (unsigned)g_next);
      return;
    }
    skip = g_next <= caught + 10 ? skip * 2 : 4;
    g_next = g_next + skip < g_way.size() ? g_next + skip : g_way.size() - 1;
    caught = g_next;
    HandsOver();
    const Place& q = g_way[g_next];
    alignas(16) float to[4] = {q.x, q.y, q.z, 1};
    MoveEntity(e, to);
    memcpy(at, to, sizeof at);
    have = true;
    Log("replay: put behind the goo, place %u (%u skipped)", (unsigned)g_next, (unsigned)skip);
    return;
  }
  if (!have) memcpy(at, p, sizeof at);
  have = true;
  // Where a fight started he is let go and stands still until it starts: the enemy needs a moment to appear.
  if (g_next && g_way[g_next - 1].kind == 1 && held != g_next) {
    held = g_next, until = now + kFightWait;
    Log("replay: stands at place %u, a fight or a scene started here", (unsigned)g_next);
  }
  if (playing) until = 0;  // the scene runs already, and he is free in it
  // Nothing gets him off a swing bar that he caught because he was put next to it: tools/route.py learns the place and leaves it out.
  static ULONGLONG hangs;
  if (holding != 13) hangs = now;
  if (now - hangs > kHangs) {
    g_done = true;
    Log("replay: STUCK on a bar at %.1f %.1f %.1f, place %u of %u", grabbed[0], grabbed[1], grabbed[2], (unsigned)g_next,
        (unsigned)g_way.size());
    return;
  }
  if (now < until) {
    progress = real;
    have = false;
    return;
  }
  if (g_loading && real - g_loading < kLoading) {  // stay where he is, held in the air
    progress = real;
    Hold(e, at);
    return;
  }
  if (g_next >= g_way.size()) {
    if (!since) since = now;
    if (now - since < kEnd) return;
    g_done = true;
    Log("replay: done at %.1f %.1f %.1f", p[0], p[1], p[2]);
    return;
  }
  static ULONGLONG stay;  // at a place of kind 2 or 3
  if (now < stay) {
    if (g_way[g_next - 1].kind == 3) have = false;
    else Hold(e, at);
    return;
  }
  if (int kind = g_way[g_next].kind; kind == 8) {
    static ULONGLONG asked;
    if (!asked) asked = now, Log("replay: stands until scene %08x is ready", g_way[g_next].scene);
    progress = real;
    have = false;
    bool ready = false;
    for (auto& s : g_scenes) ready |= s.first == g_way[g_next].scene && s.second > 0;
    if (!ready && now - asked < kReadyWait) return;
    Log("replay: scene %08x %s after %.1f s", g_way[g_next].scene, ready ? "is ready" : "is NOT ready", (now - asked) / 1000.0);
    asked = 0;
    g_next++;
    return;
  } else if (kind >= 5) {
    const Place& q = g_way[g_next];
    progress = real;
    have = false;
    if (!HandsBusy() && (holding == 9 || holding == 13)) return;  // LetGo first
    if (HandsTick(e, {q.x, q.y, q.z, q.facing, q.cx, q.cy, q.turn}, kind)) g_next++;
    return;
  } else if (!Walks(kind)) {
    const Place& q = g_way[g_next++];
    at[0] = q.x, at[1] = q.y, at[2] = q.z;
    Hold(e, at);
    stay = now + (kind == 3 ? kLand : kHop);
    return;
  }
  alignas(16) float to[4] = {at[0], at[1], at[2], 1};
  for (float left = g_speed * seconds; left > 0 && g_next < g_way.size() && Walks(g_way[g_next].kind);) {
    const Place& q = g_way[g_next];
    float d = Distance(to, q);
    float part = d > left ? left / d : 1;
    to[0] += (q.x - to[0]) * part, to[1] += (q.y - to[1]) * part, to[2] += (q.z - to[2]) * part;
    left -= d;
    if (d <= left + d && g_way[g_next++].kind == 1) break;
  }
  memcpy(at, to, sizeof at);
  Hold(e, at);
}

typedef int(WINAPI* PeekFn)(void* msg, void* wnd, UINT a, UINT b, UINT c);
PeekFn g_peek;
int WINAPI PeekHook(void* msg, void* wnd, UINT a, UINT b, UINT c) {
  ReplayTick();
  return g_peek(msg, wnd, a, b, c);
}

}  // namespace

void ReplayScene(unsigned id, int state) {
  for (auto& s : g_scenes)
    if (s.first == id) {
      s.second = state;
      return;
    }
  g_scenes.push_back({id, state});
}

void ReplayLoading() {
  if (g_started) g_loading = GetTickCount64();
}

void InstallRoutePlay() {
  char v[MAX_PATH];
  if (GetEnvironmentVariableA("UNSEALED_TEST_REPLAYSPEED", v, sizeof v)) g_speed = (float)atof(v);
  if (!GetEnvironmentVariableA("UNSEALED_TEST_REPLAY", v, sizeof v)) return;
  if (FILE* f = fopen(v, "r")) {
    for (char line[200]; fgets(line, sizeof line, f);) {
      Place q = {};
      if (sscanf(line, "%f %f %f %d %f %f %f %f", &q.x, &q.y, &q.z, &q.kind, &q.facing, &q.cx, &q.cy, &q.turn) < 4) continue;
      if (q.kind == 8) sscanf(line, "%*f %*f %*f %*d %x", &q.scene);
      g_way.push_back(q);
    }
    fclose(f);
  }
  if (!g_way.empty()) g_peek = (PeekFn)HookIat("USER32.dll", "PeekMessageA", (void*)&PeekHook, nullptr);
  Log("replay: %s, %u places, %.0f m/s", g_peek ? "ok" : "FAILED", (unsigned)g_way.size(), g_speed);
}
