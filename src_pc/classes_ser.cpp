// Serialize bodies of the title-update classes (spec: notes/dlc_class_serialize.md).
// Every class in classes_table.inc is registered. Classes without a ported Serialize use the
// opaque reader: convert.py --wrap-absent writes their objects as objId, classId, u32 len,
// blob (everything the 360 Serialize read, already converted to PC byte order). The blob
// is kept in the object's ext area so a later port can parse it.
#include "classes.h"
#include "log.h"
#include <cstdlib>

namespace {

struct OpaqueExt {
  uint32_t len;
  uint8_t* blob;
};

void SerializeOpaque(void* obj, uint8_t* ext, Serializer* s) {
  auto* e = (OpaqueExt*)ext;
  e->len = SerGet<uint32_t>(s);
  if (e->len > 64u << 20) {
    Log("opaque: obj %p bad blob length %u", obj, e->len);
    e->len = 0;
    return;
  }
  e->blob = (uint8_t*)malloc(e->len ? e->len : 1);
  SerRead(s, e->blob, e->len);
}

}  // namespace

const NewClassDef kNewClasses[] = {
#define X(name, parent) {name, parent, sizeof(OpaqueExt), &SerializeOpaque, true},
#include "classes_table.inc"
#undef X
};
const int kNewClassCount = sizeof kNewClasses / sizeof kNewClasses[0];
