// "Ghosts from the Past" under the logo of the title screen (unsealed.ini [Extras] GhostsFromThePast). Our own addition.
//
// The game has a picture GameTitle_Map with these words. The layout of the main menu (MagmaPregame_MGB) lists it among its pictures, but nothing on any page
// draws it, and the exe does not know its name. So we add an image to the title page when the layout is loaded, with the times of "Press START button":
// it appears and goes away together with that. Where it was meant to be is not known; the place, between logo and text, is ours. No game file is changed.
//
// MagmaMgbFile: +8 array {entry* data; u32 packed count} of 0x2C-byte entries, one per language; entry +8 array of bytes {u8* data; u32 count, capacity}.
// The bytes are "MAGMA", a header, the pictures and then the pages. A page is {u8 0x1C, u32 crc of its name, .., u32 number of elements, elements}.
// An element: {u8 type (0x1E image, 0x15 button), u32 name, u32 0, u8 0, u8 1, u32 0, u8 (1 = never changes), u32 number of keys, keys, ..}; behind the keys
// of an image comes the picture. Times are in frames, 30 a second. Our image is placed in the 16:9 picture, 1280 x 720 (measured: y 300 is 225 of 540).
#include "extras/gametitle.h"
#include "core/config.h"
#include "core/engine.h"
#include "core/log.h"
#include "core/patch.h"
#include <cstring>
#include <vector>

namespace {

#pragma pack(push, 1)
struct Key {
  uint32_t name, time;
  uint8_t interpolation[4], flags[2];
  uint32_t colour;
  float angle;
  int16_t pivotX, pivotY;
  int16_t left, right, top, bottom;
  uint16_t r1E;
  uint32_t white;
  uint16_t r24;
  float scaleX, scaleY;
  uint8_t r2E[11];
  uint32_t corners[4];  // colours, the highest byte is alpha
  uint32_t actions;
};
struct Image {
  uint8_t type;
  uint32_t name, r05;
  uint8_t r09, r0A;
  uint32_t r0B;
  uint8_t fixed;
  uint32_t keyCount;
  Key keys[4];
  uint8_t hasPicture;
  uint32_t picture;  // crc of the MapSpec's name
  uint32_t package;  // length of the name of another package; 0 = this one
  uint8_t r09b[5];
  uint32_t addressU, addressV;
};
#pragma pack(pop)

constexpr uint32_t kPicture = 0xa898865a;  // crc32("GameTitle_MapSpec")
constexpr int16_t kWidth = 512, kHeight = 64, kCentreX = 640, kCentreY = 456;

const uint8_t kPage[] = {0x1C, 0x5B, 0x3C, 0x65, 0x15, 0, 0, 0, 0,
                         0x1E, 0,    0,    0,    0,    0, 0, 0};  // the title page, up to the number of its elements
const uint8_t kButtonEnd[] = {0x6A, 0x86, 0xB3, 0x97, 0xF0, 0x01, 0x99, 0xEF,
                              0xB3, 0x0C, 0,    0x3D, 0xFF, 0xFF, 0xFF};  // of "Press START button"

// The only place of the pattern in [from, n), else 0
template <size_t N>
uint32_t FindOnce(const uint8_t* p, uint32_t from, uint32_t n, const uint8_t (&pattern)[N]) {
  uint32_t found = 0;
  for (uint32_t i = from; i + N <= n; i++)
    if (p[i] == pattern[0] && !memcmp(p + i, pattern, N)) {
      if (found) return 0;
      found = i;
    }
  return found;
}

Key MakeKey(uint32_t name, uint32_t time, uint8_t interpolation, uint8_t flag, bool visible) {
  Key k = {};
  k.name = name, k.time = time;
  k.interpolation[0] = interpolation, k.flags[0] = flag;
  k.colour = k.white = 0xffffffff;
  k.pivotX = kWidth / 2, k.pivotY = kHeight / 2;
  k.left = kCentreX - kWidth / 2, k.right = kCentreX + kWidth / 2;
  k.top = kCentreY - kHeight / 2, k.bottom = kCentreY + kHeight / 2;
  k.scaleX = k.scaleY = 1;
  for (uint32_t& c : k.corners) c = visible ? 0xffffffff : 0x00ffffff;
  return k;
}

Image MakeImage() {
  Image m = {};
  m.type = 0x1E, m.name = 0x67686f73, m.r0A = 1;
  m.keyCount = 4;
  // appears, waits for the button (the page stops at 210), goes away: as the button's keys
  m.keys[0] = MakeKey(1, 195, 0, 0, false);
  m.keys[1] = MakeKey(2, 210, 5, 1, true);
  m.keys[2] = MakeKey(3, 225, 5, 1, false);
  m.keys[3] = MakeKey(4, 270, 0, 0, false);
  m.hasPicture = 1, m.picture = kPicture;
  m.addressU = m.addressV = 2;
  return m;
}

struct Bytes {
  uint8_t* data;
  uint32_t count, capacity;  // capacity: low 29 bits
};
struct Entry {
  uint32_t language, platform;
  Bytes layout;
  uint8_t rest[0x18];
};
static_assert(sizeof(Entry) == 0x2C);

typedef void(__thiscall* SerializeFn)(uint8_t* self, Serializer* s);
typedef void(__thiscall* ReserveFn)(void* array, uint32_t count, int elementSize, void* heap, int);
SerializeFn g_serialize;

bool AddTitle(Bytes& b) {
  uint32_t page = FindOnce(b.data, 0, b.count, kPage);
  uint32_t end = page ? FindOnce(b.data, page, b.count, kButtonEnd) : 0;
  if (!end) return false;
  std::vector<uint8_t> v(b.data, b.data + b.count);
  Image image = MakeImage();
  uint32_t elements;
  memcpy(&elements, &v[page + sizeof kPage], 4);
  elements++;
  memcpy(&v[page + sizeof kPage], &elements, 4);
  v.insert(v.begin() + end + sizeof kButtonEnd, (uint8_t*)&image, (uint8_t*)(&image + 1));
  uint32_t size = (uint32_t)v.size();
  if (size > (b.capacity & 0x1fffffff)) ((ReserveFn)Sym("Array_Reserve"))(&b, size, 1, *(void**)Sym("g_ObjHeap"), 0);
  memcpy(b.data, v.data(), size);
  b.count = size;
  return true;
}

void __fastcall SerializeHook(uint8_t* self, void*, Serializer* s) {
  g_serialize(self, s);
  Entry* e = *(Entry**)(self + 8);
  uint32_t n = *(uint32_t*)(self + 0xC) & 0x3FFF, done = 0;
  for (uint32_t i = 0; e && i < n; i++) done += e[i].layout.data && AddTitle(e[i].layout);
  if (done) Log("title: \"Ghosts from the Past\" added to %u of %u layouts of the main menu", done, n);
}

}  // namespace

void InstallGameTitle() {
  if (!ConfigOn("Extras", "GhostsFromThePast", false)) return;
  static const uint8_t kExpect[] = {0x53, 0x55, 0x56, 0x8B, 0x74, 0x24, 0x10};
  uintptr_t vtable = Sym("MagmaMgbFile_Vtbl");
  uintptr_t* slot = vtable ? (uintptr_t*)vtable + 2 : nullptr;  // Serialize
  if (slot && Sym("Array_Reserve") && Sym("g_ObjHeap") && !memcmp((void*)*slot, kExpect, sizeof kExpect)) {
    g_serialize = (SerializeFn)*slot;
    void* hook = (void*)&SerializeHook;
    WriteMem((uintptr_t)slot, &hook, sizeof hook);
  }
  if (!g_serialize) Log("title: hook FAILED, \"Ghosts from the Past\" is not shown");
}
