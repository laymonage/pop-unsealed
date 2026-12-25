// Serializer field tracer.
//
// Records every guest load that the 360 object deserializer makes from its
// 0x8040-byte read buffer, translated to an offset within the object body, so
// that a byte-swap map can be built for every class (see tools/tracemap.py).
//
// Guest side (title-updated default.xex), see memory notes / docs:
//   sub_829F6B60(loader, id, &classId, &bodySize, &extra)  reads an entry header
//   sub_82A0E350(ser, Obj**)       instantiates + serializes one top-level object
//   sub_829EA450(stream, dst, n)   every byte entering the buffer comes through here
//   sub_829E2B70(ser, dst, scalar, comps, count)  bulk array/string read
// Serializer: +12 buffer base, +16 cur, +28 body size. The buffer is always
// contiguous from its base, so after a fill of n bytes at dst the base holds
// body offset P - (dst - base), P = body bytes filled so far.
//
// Output: binary file of 16-byte records (little-endian), path from env
// UNSEALED_TRACE (tracing is off when it is unset):
//   u8 type, u8 width, u16 aux, u32 a, u32 b, u32 c
//   1 OBJ_BEGIN  a=object id  b=body size   c=header class id
//   2 OBJ_END    a=object id  b=bytes filled c=final read offset
//   3 LOAD       width, a=body offset, b=first 4 bytes at address (as in memory), c=guest function
//   4 ARRAY      width=scalar size, aux=components, a=body offset, b=count, c=caller (lr)
//   5 NEST_BEGIN a=body offset of the nested object's objId  b=class id  c=object id
//   6 NEST_END   a=body offset just past the nested object's last byte
// Nested objects are those instantiated while a top-level window is open, by
//   sub_82A0E350 (non-top), sub_82A0E278 (internal link, tag 0) and sub_82A0E418
//   (inline link, tag 0). All three read u32 objId, u32 classId through
//   sub_8217EDD8 and then run the new object's Serialize; the 2nd such read inside
//   a frame marks the instantiation (tag 2/3 paths do fewer reads). Records nest
//   properly (BEGIN/END pairs, depth = open BEGINs).
// Env UNSEALED_TRACE_LIGHT=1 emits only types 1, 2, 5, 6 (no LOAD/ARRAY).

#include "generated/default/recomp_funcs.h"

#include <rex/ppc/hook.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

extern "C" {
u32 g_recomp_trace_lo = 0;
u32 g_recomp_trace_span = 0;
}

namespace {

struct Rec {
  u8 type, width;
  u16 aux;
  u32 a, b, c;
};
static_assert(sizeof(Rec) == 16);

constexpr u32 kBufSize = 0x8040;

std::mutex g_mutex;
std::FILE* g_out = nullptr;
u8* g_base = nullptr;
std::thread::id g_thread;
bool g_active = false;
u32 g_ser = 0, g_buf = 0, g_filled = 0, g_q = 0, g_obj = 0;
u32 g_pending_id = 0, g_pending_class = 0;
std::unordered_map<const char*, u32> g_fn_cache;

bool Light() {
  static const bool v = [] {
    const char* e = std::getenv("UNSEALED_TRACE_LIGHT");
    return e && *e == '1';
  }();
  return v;
}

struct Frame {
  u32 reads = 0, obj = 0;
  bool began = false;
};
std::vector<Frame> g_frames;

// Tracing is opt-in: nothing is written unless UNSEALED_TRACE names an output file.
void Emit(const Rec& r) {
  static bool tried = false;
  if (!g_out) {
    if (tried) return;
    tried = true;
    const char* p = std::getenv("UNSEALED_TRACE");
    if (!p || !*p) return;
    g_out = std::fopen(p, "wb");
    if (!g_out) return;
  }
  std::fwrite(&r, sizeof r, 1, g_out);
}

u32 FnAddr(const char* fn) {
  auto it = g_fn_cache.find(fn);
  if (it != g_fn_cache.end()) return it->second;
  u32 v = 0;
  if (const char* s = std::strstr(fn, "sub_")) v = static_cast<u32>(std::strtoul(s + 4, nullptr, 16));
  g_fn_cache.emplace(fn, v);
  return v;
}

u32 Be32(u8* base, u32 addr) {
  u32 v;
  std::memcpy(&v, base + addr, 4);
  return __builtin_bswap32(v);
}

u32 Offset(u32 addr) { return g_q + (addr - g_buf); }

void EndFrame(u8* base, u32 ser) {
  Frame f = g_frames.back();
  g_frames.pop_back();
  if (f.began) Emit({6, 0, 0, Offset(Be32(base, ser + 16)), 0, f.obj});
}

}  // namespace

extern "C" void recomp_trace_hit(u32 addr, u32 width, const char* fn) {
  if (Light() || !g_active || std::this_thread::get_id() != g_thread) return;
  Rec r{3, static_cast<u8>(width), 0, Offset(addr), 0, FnAddr(fn)};
  std::memcpy(&r.b, g_base + addr, 4);
  Emit(r);
}

// Entry header: remember the object id and header class id for the next object.
REX_HOOK_RAW(sub_829F6B60) {
  u32 id = ctx.r4.u32, class_out = ctx.r5.u32;
  __imp__sub_829F6B60(ctx, base);
  std::lock_guard lock(g_mutex);
  g_pending_id = id;
  g_pending_class = class_out ? Be32(base, class_out) : 0;
}

// Top-level object: open the trace window for its duration.
REX_HOOK_RAW(sub_82A0E350) {
  u32 ser = ctx.r3.u32;
  bool top = false;
  {
    std::lock_guard lock(g_mutex);
    if (!g_active) {
      top = true;
      g_active = true;
      g_thread = std::this_thread::get_id();
      g_base = base;
      g_ser = ser;
      g_buf = Be32(base, ser + 12);
      g_filled = 0;
      g_q = 0;
      g_obj = g_pending_id;
      Emit({1, 0, 0, g_obj, Be32(base, ser + 28), g_pending_class});
      g_recomp_trace_lo = g_buf;
      g_recomp_trace_span = Light() ? 0 : kBufSize;
      g_frames.clear();
    }
  }
  bool nest = !top && g_active && std::this_thread::get_id() == g_thread;
  if (nest) g_frames.emplace_back();
  __imp__sub_82A0E350(ctx, base);
  if (nest) EndFrame(base, ser);
  if (top) {
    std::lock_guard lock(g_mutex);
    g_recomp_trace_span = 0;
    Emit({2, 0, 0, g_obj, g_filled, Offset(Be32(base, ser + 16))});
    g_active = false;
    std::fflush(g_out);
  }
}

// Buffer fill: keep the address -> body offset mapping current.
REX_HOOK_RAW(sub_829EA450) {
  u32 dst = ctx.r4.u32, n = ctx.r5.u32;
  if (g_active && std::this_thread::get_id() == g_thread) {
    u32 buf = Be32(base, g_ser + 12);
    if (dst - buf < kBufSize) {
      if (buf != g_buf) {
        g_buf = buf;
        g_recomp_trace_lo = buf;
      }
      g_q = g_filled - (dst - buf);
      g_filled += n;
    }
  }
  __imp__sub_829EA450(ctx, base);
}

// Bulk array/string read: the one place that knows the element width.
REX_HOOK_RAW(sub_829E2B70) {
  if (!Light() && g_active && std::this_thread::get_id() == g_thread) {
    u32 cur = Be32(base, ctx.r3.u32 + 16);
    Emit({4, static_cast<u8>(ctx.r5.u32), static_cast<u16>(ctx.r6.u32), Offset(cur),
          ctx.r7.u32, static_cast<u32>(ctx.lr)});
  }
  __imp__sub_829E2B70(ctx, base);
}

// Nested object instantiators other than sub_82A0E350: each pushes a frame.
#define NEST_HOOK(sym)                                                                       \
  REX_HOOK_RAW(sym) {                                                                        \
    u32 ser = ctx.r3.u32;                                                                    \
    bool nest = g_active && std::this_thread::get_id() == g_thread;                          \
    if (nest) g_frames.emplace_back();                                                       \
    __imp__##sym(ctx, base);                                                                 \
    if (nest) EndFrame(base, ser);                                                           \
  }
NEST_HOOK(sub_82A0E278)
NEST_HOOK(sub_82A0E418)

// u32 read (objId / classId of an instantiator, and many other fields).
REX_HOOK_RAW(sub_8217EDD8) {
  u32 ser = ctx.r3.u32, dst = ctx.r4.u32;
  bool nest = g_active && !g_frames.empty() && g_frames.back().reads < 2 && std::this_thread::get_id() == g_thread;
  __imp__sub_8217EDD8(ctx, base);
  if (!nest) return;
  Frame& f = g_frames.back();
  u32 val = Be32(base, dst);
  if (f.reads++ == 0) {
    f.obj = val;
  } else {
    f.began = true;
    Emit({5, 0, 0, Offset(Be32(base, ser + 16)) - 8, val, f.obj});
  }
}
