// Tests only: what the replay (routeplay.cpp) does with the buttons on its way, because being there is not enough: it pulls the rings and turns the
// cranks.
//   ring   he runs to the wall, Space to get on the ring, R to pull it down with Elika
//   plate  an energize plate on a wall: the same, E while it holds him, and the game flies him, also from plate to plate, until he stands
//          or holds on
//   crank  R puts his hands on it and takes them off, W or S turns it, depending on the handle he has got: this looks which way it goes. It is turned as
//          far as in the recording and not farther, some must not go to their end.
#include "core/routelog.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include "core/testinput.h"
#include "trainer/trainer.h"
#include "fight/duel.h"
#include <windows.h>
#include <cmath>
#include <initializer_list>

namespace {

constexpr int kGround = 4, kWall = 10, kFlies = 14, kCrank = 34;  // PrinceMoveMode
constexpr float kDegrees = 57.29578f;
constexpr ULONGLONG kStand = 500, kTap = 150;               // ms
constexpr ULONGLONG kAgain = 1500;                          // ms until a button is tapped again
constexpr ULONGLONG kStill = 600;                           // ms without a turn: a step of the crank is over
constexpr ULONGLONG kRingTime = 24000, kCrankTime = 60000;  // ms for all of it
constexpr float kStepLeft = 60, kEnough = 20;               // degrees: the last step has begun; the crank is where it was

int g_step;
ULONGLONG g_began, g_stepAt, g_tapAt, g_moved;
bool g_launched, g_flown;  // the plate has launched him
int g_tapped, g_tapKey, g_turnKey;
float g_angle, g_turned, g_lastZ;

void ReleaseAll() {
  for (int vk : {(int)'W', (int)'A', (int)'S', (int)'D', (int)'R', (int)'E', VK_SPACE}) TestKey(vk, false);
  g_tapped = 0;
}
void Next(int step, ULONGLONG now) { g_step = step, g_stepAt = g_moved = now; }

void Tap(int vk, ULONGLONG now, ULONGLONG again = kAgain) {
  if (g_tapped || (now - g_tapAt < again && vk == g_tapKey)) return;
  TestKey(vk, true);
  g_tapped = g_tapKey = vk, g_tapAt = now;
}

void RunTowards(float x, float y) {
  float right[3], forward[3];
  if (!CameraAxes(right, forward)) return;
  float f = x * forward[0] + y * forward[1], r = x * right[0] + y * right[1], d = sqrtf(f * f + r * r);
  TestKey('W', f > .38f * d), TestKey('S', f < -.38f * d), TestKey('D', r > .38f * d), TestKey('A', r < -.38f * d);
}

void PutFacing(uint8_t* e, const HandsPlace& q) {
  float x = cosf(q.facing), y = sinf(q.facing);
  alignas(16) float place[4][4] = {{y, -x, 0, 0}, {x, y, 0, 0}, {0, 0, 1, 0}, {q.x, q.y, q.z, 1}};  // right, forward, up, position
  MoveEntity(e, place[3]);
  ((void(__thiscall*)(void*, const void*))Sym("Entity_SetTransform"))(e, place);
}

bool Ring(uint8_t* e, const HandsPlace& q, int mode, ULONGLONG now, bool plate) {
  float z = *(float*)(e + 0x48);
  if (g_step == 1) {
    if (now - g_stepAt < kStand) return false;
    RunTowards(cosf(q.facing), sinf(q.facing));
    if (mode == kGround && now - g_stepAt > kStand + 200) Tap(VK_SPACE, now);
    g_launched = false;
    if (mode == (plate ? kFlies : kWall)) ReleaseAll(), g_tapAt = 0, Next(2, now);
    if (now - g_stepAt > 3000) ReleaseAll(), g_step = 0;  // once more
  } else if (g_step == 2) {
    if (!plate && fabsf(z - g_lastZ) > .02f) g_moved = now;
    if (!plate && mode == kWall && now - g_moved > 150) Tap('R', now);
    if (plate && mode == kFlies) {  // each plate holds him for about a second and lets him fall without E, and one can lead to the next
      g_moved = now;
      if (g_flown) g_began = now;
      Tap('E', now, 250);
    }
    if (plate && !g_flown) {
      if (g_launched) g_flown = true;
      else if (now - g_moved > 1000) ReleaseAll(), g_step = 0;  // once more
      return false;
    }
    if (plate && now - g_moved > 1000) {
      Log("replay: flown from the plate for %.1f s", (now - g_stepAt) / 1000.0);
      return true;
    }
    if (!plate && mode == kGround) {
      Log("replay: ring, he was %.1f s on the wall", (now - g_stepAt) / 1000.0);
      return true;
    }
  }
  g_lastZ = z;
  return false;
}

bool Crank(uint8_t* e, const HandsPlace& q, int mode, ULONGLONG now) {
  auto* p = (float*)(e + 0x40);
  float angle = atan2f(p[1] - q.cy, p[0] - q.cx) * kDegrees;
  if (g_step == 1) {
    if (now - g_stepAt < kStand) return false;
    if (mode != kCrank && hypotf(hypotf(p[0] - q.x, p[1] - q.y), p[2] - q.z) > 1.5f) {  // a ledge pulled him back: put him there again
      ReleaseAll(), g_step = 0;
      return false;
    }
    Tap('R', now);
    if (mode == kCrank) g_angle = angle, g_turnKey = 'W', Next(2, now);
    return false;
  }
  if (mode != kCrank) {  // his hands are off
    if (g_step == 3 || fabsf(q.turn - g_turned) < kEnough) {
      Log("replay: crank turned by %.0f, %.0f in the recording", g_turned, q.turn);
      return true;
    }
    ReleaseAll(), Next(1, now);
    return false;
  }
  float step = remainderf(angle - g_angle, 360);
  if (fabsf(step) > .3f) g_moved = now;
  g_angle = angle, g_turned += step;
  float left = q.turn - g_turned;
  bool still = now - g_moved > kStill;
  if (g_step == 2) {
    if (fabsf(left) < kEnough && still) {
      ReleaseAll(), g_tapAt = 0, Next(3, now);
      return false;
    }
    if (step * left < 0 && fabsf(step) > .05f && now - g_stepAt > 300) {  // the wrong way
      TestKey(g_turnKey, false);
      g_turnKey = g_turnKey == 'W' ? 'S' : 'W';
      g_stepAt = now;
    } else if (now - g_moved > 3000) {  // it does not move
      TestKey(g_turnKey, false);
      g_turnKey = g_turnKey == 'W' ? 'S' : 'W';
      g_moved = now;
    }
    TestKey(g_turnKey, fabsf(left) > kStepLeft || (still && fabsf(left) >= kEnough));
  } else Tap('R', now);
  return false;
}

}  // namespace

void HandsOver() { g_step = 0, g_began = 0, g_flown = false; }

void HandsLaunched() { g_launched = true; }

bool HandsBusy() { return g_step != 0; }

void HandsPause() {
  if (g_step) ReleaseAll();
  if (g_flown) g_began = g_moved = TestClock();
  else g_step = 0;  // from the start, only the turn of a crank is kept; a cutscene in the flight from a plate does not end it
}

bool HandsTick(uint8_t* e, const HandsPlace& q, int kind) {
  bool crank = kind == 6;
  ULONGLONG now = TestClock();
  int mode = PrinceMoveMode(e);
  if (g_tapped && now - g_tapAt > kTap) TestKey(g_tapped, false), g_tapped = 0;
  if (!g_step) {
    if (!g_began) g_began = now, g_turned = 0;
    PutFacing(e, q);
    g_tapAt = 0;
    Next(1, now);
  }
  bool late = now - g_began > (crank ? kCrankTime : kRingTime);
  if (late)
    Log("replay: GIVES UP a %s, step %d, mode %d, turned %.0f of %.0f",
        crank       ? "crank"
        : kind == 7 ? "plate"
                    : "ring",
        g_step, mode, g_turned, q.turn);
  if (!late && !(crank ? Crank(e, q, mode, now) : Ring(e, q, mode, now, kind == 7))) return false;
  ReleaseAll();
  HandsOver();
  return true;
}
