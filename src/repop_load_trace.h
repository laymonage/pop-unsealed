// repop load tracing: included by the generated pch (see templates/codegen/pch_h.inja)
// right after the REX_LOAD_* definitions. Every guest load is range-checked
// against a window set by the host hooks in src/serial_trace.cpp; a hit is
// reported with the width and the guest function (from __func__).
#pragma once

extern "C" {
extern u32 g_repop_trace_lo;
extern u32 g_repop_trace_span;  // 0 = tracing off
void repop_trace_hit(u32 addr, u32 width, const char* fn);
}

static inline __attribute__((always_inline)) u32 repop_trace_chk(u32 a, u32 w, const char* fn) {
  if (static_cast<u32>(a - g_repop_trace_lo) < g_repop_trace_span) [[unlikely]]
    repop_trace_hit(a, w, fn);
  return a;
}

#define REPOP_TRACE_ADDR(x, w) (repop_trace_chk(static_cast<u32>(x), (w), __func__))

#undef REX_RAW_ADDR
#undef REX_LOAD_U8
#undef REX_LOAD_U16
#undef REX_LOAD_U32
#undef REX_LOAD_U64

#define REX_RAW_ADDR(x) (base + REPOP_TRACE_ADDR(x, 16) + REX_PHYS_HOST_OFFSET(x))
#define REX_LOAD_U8(x) \
  (*reinterpret_cast<volatile u8*>(base + REPOP_TRACE_ADDR(x, 1) + REX_PHYS_HOST_OFFSET(x)))
#define REX_LOAD_U16(x) \
  __builtin_bswap16(*reinterpret_cast<volatile u16*>(base + REPOP_TRACE_ADDR(x, 2) + REX_PHYS_HOST_OFFSET(x)))
#define REX_LOAD_U32(x) \
  __builtin_bswap32(*reinterpret_cast<volatile u32*>(base + REPOP_TRACE_ADDR(x, 4) + REX_PHYS_HOST_OFFSET(x)))
#define REX_LOAD_U64(x) \
  __builtin_bswap64(*reinterpret_cast<volatile u64*>(base + REPOP_TRACE_ADDR(x, 8) + REX_PHYS_HOST_OFFSET(x)))
