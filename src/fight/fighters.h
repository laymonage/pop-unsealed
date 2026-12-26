#pragma once
// The duel manager's fighters, shared by the interactions that the title update adds (clash.cpp, shapeshift.cpp).
// Actor (manager +0x40 Prince, +0x2a0 enemy, +0x500 Elika): +0 entity handle, +0x240 action player, +0x244 interface, +0x248 duel pack,
// +0x250 attack selector, +0x254 health, +0x259 the fight waits for it, +0x25a valid.
#include "core/engine.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace fighters {

inline uint8_t* DuelMgr() { return *(uint8_t**)Sym("g_DuelMgrPtr"); }
inline uint8_t* Prince(uint8_t* m) { return m + 0x40; }
inline uint8_t* Foe(uint8_t* m) { return m + 0x2a0; }
inline uint8_t* Sidekick(uint8_t* m) { return m + 0x500; }
inline uint8_t* Entity(const uint8_t* actor) {
  auto* h = *(uint32_t* const*)actor;
  return h && (h[2] & 0x10000000) ? (uint8_t*)h[0] : nullptr;
}
inline bool Usable(const uint8_t* a) {
  return Entity(a) && a[0x25a] && *(void* const*)(a + 0x240) && *(void* const*)(a + 0x244) && *(void* const*)(a + 0x248) &&
         *(void* const*)(a + 0x250);
}
inline float Dist(uint8_t* m) {
  auto *a = (float*)(Entity(Prince(m)) + 0x40), *b = (float*)(Entity(Foe(m)) + 0x40);
  float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
  return sqrtf(x * x + y * y + z * z);
}
// The interface's virtual functions (offset = PC slot).
template <class... A>
inline uint32_t Call(const uint8_t* actor, int slot, A... args) {
  void* i = *(void* const*)(actor + 0x244);
  return ((uint32_t(__thiscall*)(void*, A...))(*(void***)i)[slot / 4])(i, args...);
}
inline bool Guarding(const uint8_t* a) { return Call(a, 0x18c) & 0xff; }
inline int Direction(const uint8_t* a) { return (int)Call(a, 0x1e4); }
inline int State(const uint8_t* a) { return *(int*)(*(uint8_t* const*)(a + 0x244) + 0x24); }

// again: start over although this action is the current one (without it a finished action stays finished).
inline void Play(const uint8_t* actor, uint32_t action, bool again = false) {
  ((void(__thiscall*)(void*, uint32_t, uint32_t, uint32_t, uint32_t))Sym("Action_Play"))(*(void* const*)(actor + 0x240), action, again, 0,
                                                                                         0xffffffff);
}
inline bool Done(const uint8_t* actor) {
  return ((uint8_t(__thiscall*)(void*, int, int))Sym("Action_IsDone"))(*(void* const*)(actor + 0x240), 0, 1);
}
// Only valid while an action runs (Done() false).
inline float Time(const uint8_t* actor) { return ((float(__thiscall*)(void*, int))Sym("Action_Time"))(*(void* const*)(actor + 0x240), 0); }
inline float Ratio(const uint8_t* actor) {
  return ((float(__thiscall*)(void*, int))Sym("Action_Ratio"))(*(void* const*)(actor + 0x240), 0);
}

inline float Length(const uint8_t* actor, uint32_t action) {
  auto* kit = *(uint8_t* const*)(actor + 0x240);
  void* a = ((void*(__thiscall*)(void*, uint32_t))Sym("ActionKit_FindAction"))(kit, action);
  return a ? ((float(__thiscall*)(void*, void*, int))Sym("Action_Length"))(a, kit + 0x3c, 0) : 0;
}

inline uint32_t Current(const uint8_t* actor) {
  auto* a = ((uint8_t*(__thiscall*)(void*, int, int))Sym("Action_Current"))(*(void* const*)(actor + 0x240), 0, 0);
  return a ? *(uint32_t*)(a + 8) : 0;
}

inline double Now() { return *(uint64_t*)Sym("g_GameClock") / 30000.0; }  // game time, stands still in the pause menu

// Sets a fighter's CGST_* state. The engine's own setter (0x6BBF90) looks every id up in its state tree, which ends at 0x136 on PC;
// GameState_Set is the part after that lookup and takes any id.
constexpr int kFight = 0x96;
inline void SetState(const uint8_t* actor, int role, int step = -1) {
  void* mgr = *(void**)Sym("g_StateMgrPtr");
  uint8_t* e = Entity(actor);
  if (!mgr || !e) return;
  uint32_t path[6];  // the engine's: vtable, array {int* ids, count}, storage
  ((void(__thiscall*)(void*))Sym("StatePath_Ctor"))(path);
  int* ids = (int*)path[1];
  ids[0] = kFight;
  ids[1] = role;
  ids[2] = step;
  ((void(__thiscall*)(void*, void*, void*))Sym("GameState_Set"))(mgr, e + 0xc4, path);
  ((void(__thiscall*)(void*))Sym("StatePath_Dtor"))(path);
}
inline uint8_t* Body(void* entity) { return ((uint8_t*(__thiscall*)(void*))Sym("Entity_Body"))(entity); }
// The fighter passes through characters (collision layer 0x14) and stands still, as in the ledge struggle (PC 0x6BC200).
inline void HoldBody(void* entity) {
  uint8_t* b = Body(entity);
  memset(b + 0x590, 0, 16);  // velocity
  ((void(__thiscall*)(void*, int))Sym("Body_PushLayer"))(b + 0x74, 0x14);
  b[0x5d0] = 1;
}
inline void ReleaseBody(void* entity) {
  uint8_t* b = Body(entity);
  uint8_t* c = b + 0x74;
  b[0x5d0] = 1;
  if (int n = *(int*)(c + 0x18)) {
    int last = (*(int**)(c + 0x1c))[n - 1];
    *(int*)(c + 0x18) = n - 1;
    if ((*(int*)c & 0x3f) != last) ((void(__thiscall*)(void*, int))Sym("Body_SetLayer"))(c, last);
  }
}
inline bool Busy(uint8_t* m) { return *(void**)(m + 0x774) || *(void**)(m + 0x778); }

}  // namespace fighters
