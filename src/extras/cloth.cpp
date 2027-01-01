// Loose cloth above 30 fps (Elika's belt and sleeve, parts of the Prince and the Corrupted King): SkinnedSoftBody makes one step of 1/30 s in every frame,
// whatever the frame's time is, so at 400 fps the cloth moved 13 times too fast and stood still most of the time. Here it makes a step when 1/30 s has
// passed. The frames in between show a place between those of the last two steps, carried along with the character (who may walk, turn, or be put
// somewhere else by a cutscene). The sewn-on edge is put onto the body's present pose, and the rest follows it from link to link. Part of
// Display.FixHighFPS, see framesteps.cpp.
//
// Not a distance from the body in all places: parts of the body's mesh hang on swinging bones (PendulumBoneModifier), and a flick of these threw the
// Prince's scarf up after a cut of the camera.
//
// The object (GOG step 0x8FE900): +0x0C mesh, +0x44 places in the world (3 floats each), +0x4C normals, +0x5C and +0x64 the same in the rest pose, +0x94
// flags of the vertices (1 = sewn on), +0x130 links (two vertices and a length), +0x160 the character's matrix at the last step, +0x1F0 "was moved in the
// last frame too"; otherwise the cloth starts at the body.
#include "extras/framesteps.h"
#include "core/engine.h"
#include "core/patch.h"
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <unordered_map>
#include <utility>
#include <vector>

namespace {

struct Vec3 {
  float x, y, z;
};
struct Matrix {
  float m[4][4];  // three axes and the place
};
struct Shape {
  std::vector<Vec3> places;
  Matrix character;
};
struct Cloth {
  unsigned frame = 0;                                 // the last one in which it was updated
  float part = 0;                                     // of the step that has begun, 0 to 1
  Shape before, now;                                  // after the last two steps
  std::vector<std::pair<unsigned, unsigned>> follow;  // vertex, and one nearer to the edge that it follows; in the order from the edge
};
std::unordered_map<uint8_t*, Cloth> g_cloths;
SRWLOCK g_lock = SRWLOCK_INIT;

typedef void(__thiscall* StepFn)(uint8_t* cloth, float seconds);
StepFn g_step;
StepFn g_readBones;  // the body's present pose
typedef bool(__thiscall* HasOwnFn)(uint8_t* link);
typedef void(__thiscall* GetOwnFn)(uint8_t* link, Matrix* to);
typedef uint8_t*(__thiscall* ParentMatrixFn)(uint8_t* parent);
HasOwnFn g_hasOwn;
GetOwnFn g_getOwn;
ParentMatrixFn g_parentMatrix;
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

bool SewnOn(uint8_t* cloth, unsigned i) { return At<uint8_t*>(cloth, 0x94)[i] & 1; }

void Keep(uint8_t* cloth, Shape& to) {
  const Vec3* places = At<Vec3*>(cloth, 0x44);
  to.places.assign(places, places + Count(cloth));
  to.character = At<Matrix>(cloth, 0x160);
}

void FindFollowers(uint8_t* cloth, Cloth& c) {
  struct Link {
    unsigned a, b;
    float length;
  };
  const Link* links = At<Link*>(cloth, 0x130);
  const unsigned n = Count(cloth), count = At<unsigned>(cloth, 0x134) & 0x3fff;
  std::vector<unsigned> steps(n, ~0u);  // links to the edge
  for (unsigned i = 0; i < n; i++)
    if (SewnOn(cloth, i)) steps[i] = 0;
  c.follow.clear();
  for (unsigned d = 0, found = 1; found; d++) {
    found = 0;
    for (unsigned i = 0; i < count; i++) {
      unsigned a = links[i].a, b = links[i].b;
      if (a >= n || b >= n) continue;
      if (steps[b] == d) std::swap(a, b);
      if (steps[a] != d || steps[b] <= d) continue;
      steps[b] = d + 1;
      c.follow.push_back({b, a});
      found++;
    }
  }
}

// The character's present matrix, as the step reads it.
const Matrix& Character(uint8_t* cloth, Matrix& own) {
  if (g_hasOwn(cloth + 0x104)) {
    g_getOwn(cloth + 0x104, &own);
    return own;
  }
  uint8_t* entity = At<uint8_t*>(At<uint8_t*>(cloth, 0x40), 8);
  uint8_t* parent = At<uint8_t*>(entity, 0x50);
  return *(Matrix*)(parent ? g_parentMatrix(parent) : entity + 0x10);
}

// What moves a place along with the character from one matrix to another.
Matrix Between(const Matrix& from, const Matrix& to) {
  const auto& f = from.m;
  float inv[3][3];
  const float det = f[0][0] * (f[1][1] * f[2][2] - f[1][2] * f[2][1]) - f[0][1] * (f[1][0] * f[2][2] - f[1][2] * f[2][0]) +
                    f[0][2] * (f[1][0] * f[2][1] - f[1][1] * f[2][0]);
  Matrix r = {};
  if (det == 0) return {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      const int a = (j + 1) % 3, b = (j + 2) % 3, c = (i + 1) % 3, d = (i + 2) % 3;
      inv[i][j] = (f[a][c] * f[b][d] - f[a][d] * f[b][c]) / det;
    }
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++)
      for (int k = 0; k < 3; k++) r.m[i][j] += inv[i][k] * to.m[k][j];
  for (int j = 0; j < 3; j++) {
    r.m[3][j] = to.m[3][j];
    for (int k = 0; k < 3; k++) r.m[3][j] -= f[3][k] * r.m[k][j];
  }
  return r;
}
Vec3 Moved(const Vec3& p, const Matrix& by) {
  const auto& m = by.m;
  return {p.x * m[0][0] + p.y * m[1][0] + p.z * m[2][0] + m[3][0], p.x * m[0][1] + p.y * m[1][1] + p.z * m[2][1] + m[3][1],
          p.x * m[0][2] + p.y * m[1][2] + p.z * m[2][2] + m[3][2]};
}

void Show(uint8_t* cloth, const Cloth& c, float seconds) {
  const unsigned n = Count(cloth), normals = At<unsigned>(cloth, 0x50) & 0x3fff;
  Vec3 *places = At<Vec3*>(cloth, 0x44), *normal = At<Vec3*>(cloth, 0x4c);
  const std::vector<Vec3> keep(places, places + n), keepNormals(normal, normal + normals);
  alignas(16) Matrix own;
  const Matrix& character = Character(cloth, own);
  const Matrix before = Between(c.before.character, character), now = Between(c.now.character, character);
  std::vector<Vec3> moved(n);  // by the edge
  for (unsigned i = 0; i < n; i++) {
    const Vec3 u = Moved(c.before.places[i], before), v = Moved(c.now.places[i], now);
    places[i] = {u.x + (v.x - u.x) * c.part, u.y + (v.y - u.y) * c.part, u.z + (v.z - u.z) * c.part};
    if (!SewnOn(cloth, i)) continue;
    const Vec3 b = OnBody(cloth, i);
    moved[i] = {b.x - places[i].x, b.y - places[i].y, b.z - places[i].z};
    places[i] = b;
  }
  for (auto [i, edge] : c.follow) {
    const Vec3 d = moved[i] = moved[edge];
    places[i] = {places[i].x + d.x, places[i].y + d.y, places[i].z + d.z};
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
  const bool known = c.frame && frame - c.frame <= 1 && c.now.places.size() == Count(cloth) && At<uint8_t>(cloth, 0x1f0);
  if (s >= 1 || off) {
    c.frame = 0;
    return g_step(cloth, seconds);
  }
  if (known && frame == c.frame) return;
  c.frame = frame;
  if (!known) {
    g_step(cloth, seconds);
    Keep(cloth, c.now);
    c.before = c.now;
    FindFollowers(cloth, c);
    c.part = 0;
    return;
  }
  c.part += s;
  if (c.part >= 1) {
    c.part -= 1;
    g_step(cloth, seconds);
    std::swap(c.before, c.now);
    Keep(cloth, c.now);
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
  const auto called = [step](int at) { return step && step[at] == 0xE8 ? step + at + 5 + *(int*)(step + at + 1) : nullptr; };
  if (!step) return false;
  g_readBones = (StepFn)called(0x435);
  g_hasOwn = (HasOwnFn)called(0xC6);
  g_getOwn = (GetOwnFn)called(0xDA);
  g_parentMatrix = (ParentMatrixFn)called(0x177);
  if (!g_readBones || !g_hasOwn || !g_getOwn || !g_parentMatrix) return false;
  g_step = (StepFn)Detour((uintptr_t)step, (void*)&StepHook, sizeof kProlog, kProlog);
  return g_step != nullptr;
}
