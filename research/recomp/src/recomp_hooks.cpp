// The Xbox 360 game, recompiled with ReXGlue (research only, see notes/recomp.md)

#include "generated/default/recomp_funcs.h"

// UNSEALED_TRACE_MOVERS=1: log how the movers of the traps (ProgressionModifier type 4) run: updates per mover, position, clock resets.
#include <rex/ppc/hook.h>

#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>

namespace {
u32 MvBe32(u8* base, u32 a) {
  u32 v;
  std::memcpy(&v, base + a, 4);
  return __builtin_bswap32(v);
}
float MvF(u8* base, u32 a) {
  u32 v = MvBe32(base, a);
  float f;
  std::memcpy(&f, &v, 4);
  return f;
}
unsigned long long MvClock(u8* base, u32 a) { return (unsigned long long)MvBe32(base, a) << 32 | MvBe32(base, a + 4); }
u32 MvId(u8* base, u32 self) {
  u32 h = MvBe32(base, self + 12);
  return h ? MvBe32(base, h + 12) : 0;
}
bool MvOn() {
  static const bool on = std::getenv("UNSEALED_TRACE_MOVERS") != nullptr;
  return on;
}
constexpr u32 kGameClock = 0x82E33D18;
struct Mover {
  unsigned calls;
  unsigned long long next;
};
std::map<u32, Mover> g_movers;
std::mutex g_moversLock;
}  // namespace

REX_EXTERN(__imp__sub_823BBAD0);
REX_HOOK_RAW(sub_823BBAD0) {
  u32 self = ctx.r3.u32;
  __imp__sub_823BBAD0(ctx, base);
  if (!MvOn() || MvBe32(base, self + 20) != 4) return;
  std::lock_guard<std::mutex> l(g_moversLock);
  Mover& m = g_movers[self];
  m.calls++;
  unsigned long long now = MvClock(base, kGameClock);
  if (now < m.next && now + 90000 > m.next) return;
  m.next = now + 60000;
  REXLOG_INFO("mover {:08X} calls {} pos {:.3f} mode {} now {:.2f} start {:.2f}", MvId(base, self), m.calls, MvF(base, self + 100),
              MvBe32(base, self + 44), now / 30000.0, MvClock(base, self + 112) / 30000.0);
}

REX_EXTERN(__imp__sub_823A2E60);
REX_HOOK_RAW(sub_823A2E60) {
  u32 self = ctx.r3.u32, lr = (u32)ctx.lr;
  __imp__sub_823A2E60(ctx, base);
  if (MvOn() && MvBe32(base, self + 20) == 4)
    REXLOG_INFO("mover {:08X} reset from {:08X} now {:.2f}", MvId(base, self), lr, MvClock(base, kGameClock) / 30000.0);
}

// The switches of the wall blobs (BhvTremor), with the callers: who wakes a blob.
namespace {
void MvSwitch(PPCContext& ctx, u8* base, u32 control, const char* what) {
  u32 holder = MvBe32(base, control + 8);
  if (!MvOn() || !holder) return;
  char stack[200] = "";
  size_t n = 0;
  u32 sp = ctx.r1.u32, lr = (u32)ctx.lr;
  for (int i = 0; i < 14 && n < sizeof stack - 10; i++) {
    n += snprintf(stack + n, sizeof stack - n, " %08X", lr);
    sp = MvBe32(base, sp);
    if (!sp) break;
    lr = MvBe32(base, sp - 8);
  }
  REXLOG_INFO("blob {:08X} {} now {:.2f} pos {:.3f} from{}", MvId(base, holder + 16), what, MvClock(base, kGameClock) / 30000.0,
              MvF(base, holder + 16 + 100), stack);
}
}  // namespace

REX_EXTERN(__imp__sub_827E5790);
REX_HOOK_RAW(sub_827E5790) {
  MvSwitch(ctx, base, ctx.r3.u32, "on");
  __imp__sub_827E5790(ctx, base);
}
REX_EXTERN(__imp__sub_827E5818);
REX_HOOK_RAW(sub_827E5818) {
  MvSwitch(ctx, base, ctx.r3.u32, "off");
  __imp__sub_827E5818(ctx, base);
}

// UNSEALED_TEST_PAD="seconds:buttons,...": presses buttons of the first controller for 0.3 s (hex XINPUT_GAMEPAD bits: 10 START, 1000 A), for
// runs without anybody at the controls. Seconds count from the first time the game reads the controller.
#include <chrono>

REX_EXTERN(__imp__sub_82AE7838);
REX_HOOK_RAW(sub_82AE7838) {
  u32 user = ctx.r3.u32, state = ctx.r4.u32;
  __imp__sub_82AE7838(ctx, base);
  static const char* pad = std::getenv("UNSEALED_TEST_PAD");
  if (!pad || user != 0 || !state) return;
  static const auto t0 = std::chrono::steady_clock::now();
  double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
  unsigned press = 0;
  for (const char* p = pad; p; p = std::strchr(p, ',') ? std::strchr(p, ',') + 1 : nullptr) {
    double s = 0;
    unsigned b = 0;
    if (sscanf(p, "%lf:%x", &s, &b) == 2 && t >= s && t < s + 0.3) press |= b;
  }
  static unsigned packet;
  if (ctx.r3.u32 != 0) std::memset(base + state, 0, 16), ctx.r3.u64 = 0;
  u32 n = __builtin_bswap32(++packet);
  std::memcpy(base + state, &n, 4);
  base[state + 4] |= (u8)(press >> 8);
  base[state + 5] |= (u8)press;
}
