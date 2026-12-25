// Start the Epilogue DLC without the front-end menu (opt-in: UNSEALED_AUTOSTART_DLC=1).
//
// Use with scimitar.ini COMMANDLINE /world:DLCWorld ... /mission:DLC_Root /startupmenu:off.
//
// Why: load-on-demand objects that belong to the DLC are looked up in the forge
// registry under loader+12, the id of the DLC's *_lod_dlc.forge. That id is
// registered only when a DLC content package is *activated*, which normally
// happens in the menu handler for Extras -> Epilogue (sub_8264D070):
//   sub_82471510([0x82E08B08] + 104, pkg)   fire "package activated" delegate
//        -> sub_82441A78(loader, pkg) -> sub_824376C8 registers DLCxxxROOT:\..._lod_dlc.forge,
//           id -> loader+12 (0x000F0F0F = none)
//   sub_8263E718([0x82E08AD0], pkg)          game+888 = current DLC package
// and the package itself only exists after the content manager has enumerated
// DLC (sub_8217FEB0([0x82E08ACC]) wakes thread sub_8220D0F0 -> sub_82205EA0,
// which mounts DLC19B91F24ROOT: and fills cm+364 with packages). The menus
// trigger that enumeration; /startupmenu:off never does. Without it the first
// DLC load-on-demand request (sub_82441B28 -> ... -> sub_82A13780) looks up id
// 0x000F0F0F in the registry (sub_829F1088), gets null and reads null+0x28.
//
// Fix: right after the loader subscribes its package callbacks (sub_82451838,
// called on the main thread from sub_821FAFD0 before the world loads), request
// enumeration, wait for it, and activate the first DLC package exactly as the
// menu does.

#include "generated/default/recomp_funcs.h"

#include <rex/ppc/hook.h>

#include <chrono>
#include <cstdlib>
#include <cstring>
#include <thread>

namespace {

constexpr u32 kContentManager = 0x82E08ACC;  // DLC content manager (thread + package list)
constexpr u32 kGame = 0x82E08AD0;            // game/session object, +888 = active DLC package
constexpr u32 kContentEvents = 0x82E08B08;   // +104 package-activated delegate, +124 deactivated
constexpr u32 kNoForgeId = 0x000F0F0F;

u32 Be32(u8* base, u32 addr) {
  u32 v;
  std::memcpy(&v, base + addr, 4);
  return __builtin_bswap32(v);
}

bool AutostartEnabled() {
  const char* env = std::getenv("UNSEALED_AUTOSTART_DLC");
  return env && *env == '1';
}

void ActivateDlc(PPCContext& ctx, u8* base, u32 loader) {
  u32 cm = Be32(base, kContentManager), game = Be32(base, kGame), ev = Be32(base, kContentEvents);
  if (!cm || !game || !ev) {
    REXLOG_INFO("dlcboot: managers missing cm={:08X} game={:08X} ev={:08X}", cm, game, ev);
    return;
  }
  // Request an enumeration (sets cm+385, signals cm+396) and wait for the thread to clear cm+385.
  rex::ppc::Call<void>(ctx, base, sub_8217FEB0, cm);
  for (int i = 0; i < 400 && base[cm + 385]; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(50));
  u32 arr = Be32(base, cm + 364), n = ((Be32(base, cm + 368) >> 16) & 0xFFFC) / 4;
  if (base[cm + 385] || !n) {
    REXLOG_INFO("dlcboot: no DLC package (pending={} count={})", base[cm + 385], n);
    return;
  }
  u32 pkg = Be32(base, arr);  // package object, vtable 0x820764E0, +36 = "DLCxxxxxxxx:" device name
  REXLOG_INFO("dlcboot: activating DLC package {:08X} '{}' ({} found)", pkg,
              reinterpret_cast<const char*>(base + pkg + 36), n);
  rex::ppc::Call<void>(ctx, base, sub_82471510, ev + 104, pkg);
  rex::ppc::Call<void>(ctx, base, sub_8263E718, game, pkg);
  REXLOG_INFO("dlcboot: activated, lod_dlc forge id (loader+12)={:08X} game+888={:08X}", Be32(base, loader + 12),
              Be32(base, game + 888));
}

}  // namespace

// Loader::SubscribeContentPackages(loader): base *_lod forge id -> loader+8, callbacks on kContentEvents.
REX_HOOK_RAW(sub_82451838) {
  u32 loader = ctx.r3.u32;
  __imp__sub_82451838(ctx, base);
  if (AutostartEnabled()) ActivateDlc(ctx, base, loader);
}

// Forge registry lookup by id (array at this+164); returns null for unknown ids and the
// caller dereferences it. Log the case so a missing registration is obvious.
REX_HOOK_RAW(sub_829F1088) {
  u32 self = ctx.r3.u32, id = ctx.r4.u32;
  u32 arr = Be32(base, self + 164), n = ((Be32(base, self + 168) >> 16) & 0xFFFC) / 4;
  bool found = false;
  for (u32 i = 0; i < n && !found; ++i) found = Be32(base, Be32(base, arr + i * 4) + 4) == id;
  if (!found)
    REXLOG_INFO("dlcboot: forge id {:08X} not registered (lr={:08X}){}", id, static_cast<u32>(ctx.lr),
                id == kNoForgeId ? ", DLC package was never activated" : "");
  __imp__sub_829F1088(ctx, base);
}
