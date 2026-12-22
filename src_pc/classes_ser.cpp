// Serialize bodies of the title-update classes (spec: notes/dlc_class_serialize.md).
// Every class in classes_table.inc is registered. Classes without a ported Serialize use the
// opaque reader: convert.py --wrap-absent writes their objects as objId, classId, u32 len,
// blob (everything the 360 Serialize read, already converted to PC byte order). The blob
// is kept in the object's ext area so a later port can parse it.
#include "classes.h"
#include "energize.h"
#include "log.h"
#include <cstdlib>
#include <cstring>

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

// Classes whose 360 body is their PC-native parent's body followed by new fields. The parent's own Serialize reads
// its part, so the native code this object inherits works on real data; only the tail stays an opaque blob.
bool HasNativePrefix(const char* name) {
  static const char* const k[] = {"DuelPackAddon", "EnableGraphRuleExecution2", "PlayVocalizationExecution2",
                                  "FXPopTargetEntityOperator2", "MagicPlateEnergizeComponentParams"};
  for (const char* n : k)
    if (!strcmp(n, name)) return true;
  return false;
}

}  // namespace

void SerializeNativePrefix(void* obj, uint8_t* ext, Serializer* s, void(__thiscall* native)(void*, Serializer*),
                           const char* name) {
  auto* e = (OpaqueExt*)ext;
  uint32_t len = SerGet<uint32_t>(s);
  uint32_t start = SerPos(s);
  native(obj, s);
  uint32_t used = SerPos(s) - start;
  static int logged;
  if (logged < 60 || used > len) {
    logged++;
    Log("native prefix: %s obj %p read %u of %u bytes%s", name, obj, used, len, used > len ? " - OVERRUN" : "");
  }
  e->len = used > len ? 0 : len - used;
  e->blob = (uint8_t*)malloc(e->len ? e->len : 1);
  SerRead(s, e->blob, e->len);
  if (!strcmp(name, "MagicPlateEnergizeComponentParams")) EnergizeParamsLoaded(e->blob, e->len);
}

const NewClassDef kNewClasses[] = {
#define X(name, parent) {name, parent, sizeof(OpaqueExt), &SerializeOpaque, true, HasNativePrefix(name)},
#include "classes_table.inc"
#undef X
};
const int kNewClassCount = sizeof kNewClasses / sizeof kNewClasses[0];
