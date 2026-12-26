// Curly single quotes for the PC subtitle font.
//
// Many English lines (385 of the Epilogue, 122 of the base game) use U+2019, some U+2018. The Xbox draws them with
// "Eng XBOX 32" (MagmaFontEngXBOX), which has both; its PC counterpart "Eng PC 32" (MagmaFontEngPC) does not, so the PC
// shows the crossed-out box of the default glyph. The PC font does have U+201C/U+201D in the right size, and each is two of
// the single marks side by side. So we add the two missing glyphs to the font's table when it is loaded; they point at the
// second mark of the double quotes in the existing texture. No game file, texture or text is changed.
//
// MagmaMftFile: +8 array {entry* data; u32 packed count} of 0x2C-byte entries, one per language; entry +8 u8* blob, +0xC size.
// Blob: header, "\x0A" "PixmapFont", u16 count, count * Glyph, then the lookup table: for each of the 256 high bytes u8 present
// and, if present, u16 glyph index[256] (0 = default glyph), then f32, f32, u8 texture count, per texture {u32 length, the
// material's id as text, "TGA32", at most 5 zero bytes}. The rest up to the fixed blob size is filler (> 200 bytes here).
#include "ui/font.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstring>

#pragma pack(push, 1)
struct Glyph {
  uint16_t code, w, h;
  int16_t x, y;
  uint16_t advance;
  float u0, v0, u1, v1;  // at texel centres; w + 1 by h + 1 texels
  uint16_t zero;
};
#pragma pack(pop)
static_assert(sizeof(Glyph) == 30);

namespace {

constexpr char kFontName[] = "Eng PC 32";
constexpr float kTexW = 128;

const uint8_t* Find(const uint8_t* p, uint32_t n, const char* s, uint32_t len) {
  for (uint32_t i = 0; i + len <= n; i++)
    if (!memcmp(p + i, s, len)) return p + i;
  return nullptr;
}

// The single mark is texels [first .. last] (offsets from the double quote's left edge) of the double quote.
Glyph SingleQuote(const Glyph& dbl, uint16_t code, int first) {
  Glyph g = dbl;
  g.code = code;
  g.u0 = dbl.u0 + first / kTexW;
  g.w = (uint16_t)(dbl.w - first);
  g.x = (int16_t)(dbl.x + 3);
  g.advance = (uint16_t)(dbl.advance - 4);  // the marks are 4 texels apart
  return g;
}

}  // namespace

FontPatch AddSingleQuotes(uint8_t* blob, uint32_t size) {
  if (!Find(blob, size < 0x100 ? size : 0x100, kFontName, sizeof kFontName - 1)) return FontPatch::OtherFont;
  const uint8_t* tag = Find(blob, size,
                            "\x0A"
                            "PixmapFont",
                            11);
  if (!tag) return FontPatch::BadLayout;
  uint32_t cnt = (uint32_t)(tag - blob) + 11;
  if (cnt + 2 > size) return FontPatch::BadLayout;
  uint16_t n;
  memcpy(&n, blob + cnt, 2);
  uint32_t glyphs = cnt + 2, table = glyphs + n * sizeof(Glyph), end = table, page20 = 0;
  for (int page = 0; page < 256; page++) {
    if (end >= size || blob[end] > 1) return FontPatch::BadLayout;
    if (page == 0x20 && blob[end]) page20 = end + 1;
    end += blob[end] ? 1 + 512 : 1;
  }
  Glyph add[2];
  const uint8_t* tex = Find(blob + end, size - end < 64 ? size - end : 64, "TGA32", 5);
  if (!page20 || !tex || (uint32_t)(tex - blob) + 5 + 16 + sizeof add > size) return FontPatch::BadLayout;
  auto index = [&](uint16_t code) {
    uint16_t v;
    memcpy(&v, blob + page20 + 2 * (code & 0xFF), 2);
    return v;
  };
  if (index(0x2018) || index(0x2019)) return FontPatch::AlreadyThere;
  Glyph left, right;
  if (!index(0x201C) || !index(0x201D) || index(0x201C) >= n || index(0x201D) >= n) return FontPatch::BadLayout;
  memcpy(&left, blob + glyphs + index(0x201C) * sizeof(Glyph), sizeof left);
  memcpy(&right, blob + glyphs + index(0x201D) * sizeof(Glyph), sizeof right);
  // the offsets below were read off this very texture
  if (left.code != 0x201C || right.code != 0x201D || left.w != 12 || right.w != 12) return FontPatch::BadLayout;
  add[0] = SingleQuote(left, 0x2018, 7);
  add[1] = SingleQuote(right, 0x2019, 7);

  memmove(blob + table + sizeof add, blob + table, size - table - sizeof add);  // drops filler only
  memcpy(blob + table, add, sizeof add);
  page20 += sizeof add;
  for (uint16_t i = 0; i < 2; i++) {
    uint16_t v = n + i;
    memcpy(blob + page20 + 2 * (add[i].code & 0xFF), &v, 2);
  }
  n += 2;
  memcpy(blob + cnt, &n, 2);
  return FontPatch::Done;
}

#ifndef FONT_TEST
namespace {

struct FontEntry {
  uint32_t a, b;
  uint8_t* blob;
  uint32_t size;
  uint8_t rest[0x1C];
};
static_assert(sizeof(FontEntry) == 0x2C);

typedef void(__thiscall* SerializeFn)(uint8_t* self, Serializer* s);
SerializeFn g_serialize;

void __fastcall SerializeHook(uint8_t* self, void*, Serializer* s) {
  g_serialize(self, s);
  FontEntry* e = *(FontEntry**)(self + 8);
  uint32_t n = *(uint32_t*)(self + 0xC) & 0x3FFF;
  uint32_t done = 0, bad = 0;
  for (uint32_t i = 0; e && i < n; i++) {
    if (!e[i].blob) continue;
    FontPatch r = AddSingleQuotes(e[i].blob, e[i].size);
    done += r == FontPatch::Done;
    bad += r == FontPatch::BadLayout;
  }
  if (done || bad)
    Log("font: curly single quotes added to %u of %u language tables of \"%s\"%s", done, n, kFontName,
        bad ? " (others: UNEXPECTED LAYOUT)" : "");
}

}  // namespace

void InstallFontHooks() {
  static const uint8_t kExpect[] = {0x53, 0x55, 0x8B, 0x6C, 0x24, 0x0C};
  uintptr_t f = Sym("MagmaMftFile_Serialize");
  if (f) g_serialize = (SerializeFn)Detour(f, (void*)&SerializeHook, sizeof kExpect, kExpect);
  if (!g_serialize) Log("font: hook FAILED, curly apostrophes will show as boxes");
}
#endif
