// Room around the Prince in a fight, as the title update has it in the Epilogue.
// - A complex attack begins (event 0x3b): he is pushed away from the walls near him. A clash attack (type 6) needs more room; the TU looks in all
//   8 directions for it and uses the duel pack's extra room of the attack only straight ahead (8277C3F0, 826EB7E8, 826EDED8). PC (0x733EC8) looks in
//   5 directions and adds the extra room in each.
// - The scan for walls and ledges around him sees 10 m far instead of 8 (8275A920), in all 8 directions instead of 6 (8273BFB0).
#include "fight/walls.h"
#include "dlc/dlcworld.h"
#include "core/engine.h"
#include "fight/fighters.h"
#include "core/log.h"
#include "core/patch.h"
#include <cmath>
#include <cstring>

using namespace fighters;

namespace {

constexpr int kClashAttack = 6;

// DuelMgr_AttackRoom: the pack's extra room for the current complex attack. Its only caller adds it to 1.25 * the body radius and passes the sum on
// to the push below.
typedef float(__thiscall* RoomFn)(uint8_t* m);
RoomFn g_room;
struct {
  bool set, clash;
  float extra;
} g_next;                     // for the push that follows
int AttackType(uint8_t* m) {  // of the complex attack, as in 0x7DEF80; -1 = none
  void* sel = *(void**)(Foe(m) + 0x250);
  auto* a = sel ? ((uint8_t*(__thiscall*)(void*))(*(void***)sel)[0x14 / 4])(sel) : nullptr;
  if (!a) return -1;
  auto* base = **(uint8_t** const*)(Sym("DuelMgr_AttackRoom") + 0x23);  // class of the complex attacks: mov edi, [class]
  auto* cls = ((uint8_t*(__thiscall*)(void*))(*(void***)a)[0x14 / 4])(a);
  if (*(uint16_t*)(cls + 0x64) < *(uint16_t*)(base + 0x64) || *(uint16_t*)(cls + 0x66) > *(uint16_t*)(base + 0x66)) return -1;
  return *(int*)(a + 0x70);
}
float __fastcall RoomHook(uint8_t* m, void*) {
  float extra = g_room(m);
  if (!EpilogueActive()) return extra;
  g_next = {true, AttackType(m) == kClashAttack, extra};
  return 0;
}

struct alignas(16) Hit {
  float dist, pad[3], pos[4], normal[4];
  int type;
  uint8_t moved;
  uint8_t pad2[11];
};  // moved: to a zone of the entity
static_assert(sizeof(Hit) == 0x40);
float Dot(const float* a, const float* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// The Prince's interface: finds a place `radius` away from walls; pos = the place. False = he may stay where he is.
typedef uint8_t(__thiscall* PushFn)(uint8_t* self, float* pos, float radius, uint8_t all);
PushFn g_push;
uint8_t __fastcall PushHook(uint8_t* self, void*, float* pos, float radius, uint8_t all) {
  auto next = g_next;
  g_next = {};
  if (!next.set) return g_push(self, pos, radius, all);
  uint8_t* m = DuelMgr();
  auto* entity = *(uint8_t**)(self + 4);
  float body = ((float(__thiscall*)(void*, void*))Sym("DuelMgr_BodyRadius"))(m, entity);
  if (radius < body) radius = body;
  float at[3], push[3] = {};
  memcpy(at, entity + 0x40, sizeof at);
  bool moved = false;
  // The clash's extra room (straight = true) counts from the point that was hit, straight back; the ordinary room along the wall's normal.
  auto probe = [&](int dir, float r, bool straight) {
    Hit hit = {};
    typedef uint8_t(__thiscall * ProbeFn)(uint8_t*, Hit*, void*, float, int, float);
    if (!((ProbeFn)Sym("Fighter_WallProbe"))(self - 0x68, &hit, *(void**)(self + 0x14), 0, dir, r - body)) return;
    float to[3] = {at[0] - hit.pos[0], at[1] - hit.pos[1], at[2] - hit.pos[2]};
    float away = std::sqrt(Dot(to, to));
    float missing = straight ? r - away - std::fabs(Dot(to, push))  // `to` is not normalised here in the TU either
                             : r - std::fabs(Dot(push, hit.normal)) - std::fabs(Dot(to, hit.normal));
    Log("walls: direction %d, room %.2f%s: wall at %.2f (%.2f %.2f %.2f), normal (%.2f %.2f %.2f), type %d, moved %d, missing %.2f", dir, r,
        straight ? " straight" : "", away, to[0], to[1], to[2], hit.normal[0], hit.normal[1], hit.normal[2], hit.type, hit.moved, missing);
    if (missing <= 0.0005f || (straight && away <= 0)) return;
    for (int i = 0; i < 3; i++) push[i] += straight ? to[i] / away * missing : hit.normal[i] * missing;
    moved = true;
  };
  for (int dir = next.clash ? 0 : 2; dir < (next.clash ? 8 : 7); dir++) {
    probe(dir, radius, false);
    if (!dir && next.extra > 0) probe(dir, radius + next.extra, true);
  }
  Log("walls: %s attack, room %.2f + %.2f: the Prince %s (%.2f %.2f %.2f)", next.clash ? "clash" : "complex", radius, next.extra,
      moved ? "is moved by" : "stays", push[0], push[1], push[2]);
  if (!moved) return 0;
  for (int i = 0; i < 3; i++) pos[i] = at[i] + push[i];
  pos[3] = 0;
  return 1;
}

// The scan: the range is a constant that the Prince's set-up loads, the two directions are compared with constants for the Prince only.
float g_range = 8;
uint8_t* g_dirs;
bool g_wide;

}  // namespace

void WallsTick() {
  if (!g_dirs || g_wide == EpilogueActive()) return;
  g_wide = !g_wide;
  g_range = g_wide ? 10.0f : 8.0f;
  const uint8_t none = 0x7f, seven = 7, one = 1;
  WriteMem((uintptr_t)g_dirs + 2, g_wide ? &none : &seven, 1);
  WriteMem((uintptr_t)g_dirs + 11, g_wide ? &none : &one, 1);
  uint8_t* m = DuelMgr();
  Log("walls: the Prince looks %.0f m far, %d directions%s", g_range, g_wide ? 8 : 6,
      m && Entity(Prince(m)) ? " (he is there already)" : "");
}

void InstallWallHooks() {
  static const uint8_t kRoom[] = {0x53, 0x8B, 0xD9, 0x8B, 0x8B, 0xF0, 0x04, 0x00, 0x00};  // push ebx; mov ebx, ecx; mov ecx, [ebx+0x4f0]
  static const uint8_t kPush[] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};                    // push ebp; mov ebp, esp; and esp, -16
  static const uint8_t kClass[] = {0x8B, 0x3D};                                           // mov edi, [class]
  if (!memcmp((void*)(Sym("DuelMgr_AttackRoom") + 0x21), kClass, sizeof kClass)) {
    g_push = (PushFn)Detour(Sym("Prince_PushFromWalls"), (void*)&PushHook, sizeof kPush, kPush);
    if (g_push) g_room = (RoomFn)Detour(Sym("DuelMgr_AttackRoom"), (void*)&RoomHook, sizeof kRoom, kRoom);
  }
  auto* scan = (uint8_t*)Sym("Fighter_WallScan") + 0xee;
  auto* init = (uint8_t*)Sym("Prince_FightInit") + 0x1d;
  static const uint8_t kSeven[] = {0x83, 0xFE, 0x07, 0x0F, 0x84}, kOne[] = {0x83, 0xFE, 0x01, 0x0F, 0x84};  // cmp esi, 7 / 1; je
  static const uint8_t kLoad[] = {0xF3, 0x0F, 0x10, 0x05};                                                  // movss xmm0, [8.0]
  if (!memcmp(scan, kSeven, sizeof kSeven) && !memcmp(scan + 9, kOne, sizeof kOne) && !memcmp(init, kLoad, sizeof kLoad) &&
      **(float**)(init + 4) == 8.0f) {
    const float* range = &g_range;
    WriteMem((uintptr_t)init + 4, &range, sizeof range);
    g_dirs = scan;
  }
  Log("walls: hooks %s %s", g_room && g_push ? "ok" : "FAILED", g_dirs ? "ok" : "FAILED");
}
