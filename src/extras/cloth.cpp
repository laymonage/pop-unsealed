// Loose cloth above 30 fps (Elika's belt and sleeve, parts of the Prince and the Corrupted King): SkinnedSoftBody makes one step of 1/30 s in every frame,
// whatever the frame's time is, so at 400 fps the cloth moved 13 times too fast and stood still most of the time. Here it makes a step when 1/30 s has
// passed. In every frame the cloth is put onto the body's present pose, at a distance from it between those of the last two steps, so that the sewn-on edge
// does not stay behind. Part of Display.FixHighFPS, see framesteps.cpp.
//
// The object (GOG step 0x8FE900): +0x0C mesh, +0x44 places (3 floats each), +0x4C normals, +0x5C and +0x64 the same in the rest pose, +0x1F0 "was moved in
// the last frame too"; otherwise the cloth starts at the body.
#include "extras/framesteps.h"
#include "core/engine.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {

struct Vec3 {
  float x, y, z;
};
struct Cloth {
  unsigned frame = 0;             // the last one in which it was updated
  float part = 0;                 // of the step that has begun, 0 to 1
  std::vector<Vec3> before, now;  // the distance from the body after the last two steps
};
std::unordered_map<uint8_t*, Cloth> g_cloths;
SRWLOCK g_lock = SRWLOCK_INIT;

typedef void(__thiscall* StepFn)(uint8_t* cloth, float seconds);
StepFn g_step;
StepFn g_readBones;  // the body's present pose
typedef void(__thiscall* SkinFn)(uint8_t* cloth, unsigned vertex, float* place, float* normal, const void* bones, const void* weights);

template <class T>
T& At(uint8_t* p, int offset) {
  return *(T*)(p + offset);
}
unsigned Count(uint8_t* cloth) { return At<unsigned>(cloth, 0x48) & 0x3fff; }

// Where the vertex would be if it was sewn to the body.
Vec3 OnBody(uint8_t* cloth, unsigned i) {
  uint8_t* mesh = At<uint8_t*>(cloth, 0xc);
  const Vec3 &p = At<Vec3*>(cloth, 0x5c)[i], &n = At<Vec3*>(cloth, 0x64)[i];
  alignas(16) float place[4] = {p.x, p.y, p.z, 0}, normal[4] = {n.x, n.y, n.z, 0};
  if (At<unsigned>(mesh, 0xf4)) {
    auto skin = At<SkinFn>(At<uint8_t*>(cloth, 0), 0x3c);
    skin(cloth, i, place, normal, At<uint8_t*>(mesh, 0xfc) + i * 4, At<uint8_t*>(mesh, 0xf0) + i * 16);
  }
  return {place[0], place[1], place[2]};
}

void Distances(uint8_t* cloth, std::vector<Vec3>& to) {
  const Vec3* places = At<Vec3*>(cloth, 0x44);
  to.resize(Count(cloth));
  for (unsigned i = 0; i < to.size(); i++) {
    Vec3 b = OnBody(cloth, i);
    to[i] = {places[i].x - b.x, places[i].y - b.y, places[i].z - b.z};
  }
}

void Show(uint8_t* cloth, const Cloth& c, float seconds) {
  const unsigned n = Count(cloth), normals = At<unsigned>(cloth, 0x50) & 0x3fff;
  Vec3 *places = At<Vec3*>(cloth, 0x44), *normal = At<Vec3*>(cloth, 0x4c);
  const std::vector<Vec3> keep(places, places + n), keepNormals(normal, normal + normals);
  for (unsigned i = 0; i < n; i++) {
    const Vec3 b = OnBody(cloth, i), &u = c.before[i], &v = c.now[i];
    places[i] = {b.x + u.x + (v.x - u.x) * c.part, b.y + u.y + (v.y - u.y) * c.part, b.z + u.z + (v.z - u.z) * c.part};
  }
  At<StepFn>(At<uint8_t*>(cloth, 0), 0x38)(cloth, seconds);  // normals, and the mesh that is drawn
  memcpy(places, keep.data(), n * sizeof(Vec3));
  memcpy(normal, keepNormals.data(), normals * sizeof(Vec3));
}

void __fastcall StepHook(uint8_t* cloth, void*, float seconds) {
  const float s = FrameStep();
  const unsigned frame = FrameCount();
  AcquireSRWLockExclusive(&g_lock);
  Cloth& c = g_cloths[cloth];
  ReleaseSRWLockExclusive(&g_lock);
  uint8_t* detail = At<uint8_t*>(cloth, 0x78);
  const bool off = detail && At<unsigned>(detail, 0x2c) > At<unsigned>(cloth, 0x7c);  // too far away: the game does not move it
  const bool known = c.frame && frame - c.frame <= 1 && c.now.size() == Count(cloth) && At<uint8_t>(cloth, 0x1f0);
  if (s >= 1 || off) {
    c.frame = 0;
    return g_step(cloth, seconds);
  }
  if (known && frame == c.frame) return;
  c.frame = frame;
  if (!known) {
    g_step(cloth, seconds);
    Distances(cloth, c.now);
    c.before = c.now;
    c.part = 0;
    return;
  }
  c.part += s;
  if (c.part >= 1) {
    c.part -= 1;
    g_step(cloth, seconds);
    c.before.swap(c.now);
    Distances(cloth, c.now);
  } else {
    g_readBones(cloth, seconds);
  }
  Show(cloth, c, seconds);
}

}  // namespace

void ClothForget() {
  if (g_cloths.size() < 256) return;
  for (auto i = g_cloths.begin(); i != g_cloths.end();) i = FrameCount() - i->second.frame > 1 ? g_cloths.erase(i) : std::next(i);
}

bool InstallCloth() {
  auto* step = (uint8_t*)Sym("SkinnedSoftBody_Step");
  static const uint8_t kProlog[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};  // push ebp; mov ebp, esp; and esp, -16
  constexpr int kReadBonesAt = 0x435;
  if (!step || step[kReadBonesAt] != 0xE8) return false;
  g_readBones = (StepFn)(step + kReadBonesAt + 5 + *(int*)(step + kReadBonesAt + 1));
  g_step = (StepFn)Detour((uintptr_t)step, (void*)&StepHook, sizeof kProlog, kProlog);
  return g_step != nullptr;
}
