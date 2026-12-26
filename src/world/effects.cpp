// Effects that go on without their target (the smoke of the shape-shift, FX_DLC_ShapeShifter_Loop). The engine ends an effect when an operator of
// it wants a target entity (vtable +0x44) and gets none (+0x40); this smoke hangs on the duel's enemy, and there is none between the old one and
// the new one. The TU's FXPopTargetEntityOperator2 has a flag for that (its +0x24, asked through a new vtable slot +0x48 in 823FAC48). The PC class
// has no such slot: here a flagged operator says that it wants no target, but only while 0x977ED0 asks whether the effect is finished.
#include "world/effects.h"
#include "dlc/classes.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <windows.h>

namespace {

thread_local bool t_asking;
bool g_testOff;  // UNSEALED_TEST_SMOKEOFF=1: as without this file

typedef uint8_t(__thiscall* WantsFn)(void* op);
typedef void(__thiscall* TargetFn)(void* op, void** out);
WantsFn g_wants;

uint8_t __fastcall WantsTarget(void* op, void*) {
  uint8_t r = g_wants(op);
  if (!r || !t_asking) return r;
  uint32_t len;
  const uint8_t* flag = DlcOpaqueBlob(op, &len);
  if (!flag || len != 1 || !*flag) return r;
  void* target = nullptr;
  ((TargetFn)(*(void***)op)[0x40 / 4])(op, &target);
  static bool lost;  // only for the log
  if (lost != !target) {
    lost = !target;
    Log("effects: operator %p %s", op,
        lost ? (g_testOff ? "has no target, its effect ends (test)" : "has no target, its effect goes on") : "has a target");
  }
  return g_testOff ? r : 0;
}

typedef uint8_t(__thiscall* FinishedFn)(void* effect);
FinishedFn g_finished;
uint8_t __fastcall FinishedHook(void* effect, void*) {
  t_asking = true;
  uint8_t r = g_finished(effect);
  t_asking = false;
  return r;
}

}  // namespace

void InstallEffectHooks() {
  g_testOff = GetEnvironmentVariableA("UNSEALED_TEST_SMOKEOFF", nullptr, 0) != 0;
  OverrideDlcVirtual("FXPopTargetEntityOperator2", 0x44 / 4, (void*)&WantsTarget, (void**)&g_wants);
  static const uint8_t kFinished[] = {0x83, 0xEC, 0x0C, 0x53, 0x57};  // sub esp, 0xc; push ebx; push edi
  g_finished = (FinishedFn)Detour(Sym("FxInstance_Finished"), (void*)&FinishedHook, sizeof kFinished, kFinished);
  Log("effect hooks: %s", g_finished ? "ok" : "FAIL");
}
