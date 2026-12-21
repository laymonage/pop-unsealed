#pragma once
#include "engine.h"

// Classes added by the 360 title update that the PC exe lacks. Each one is registered with
// the ClassManager right before ClassManager::Validate. Objects are built on their nearest
// PC-native ancestor (its create fn + constructor), with a copied vtable whose Serialize /
// GetClassDesc / GetClassId slots are ours. The fields of the new classes live after the
// native object, in per-class "ext" areas.
void RegisterDlcClasses(uintptr_t classMgr);
void CheckDlcClasses();  // after Validate: logs that lookups work
// Replaces vtable slot `slot` of new class `cls` (call before its first object is created). *native (optional)
// receives the slot inherited from the native ancestor.
void OverrideDlcVirtual(const char* cls, int slot, void* fn, void** native);
// The wrapped body of an object of an opaque new class (convert.py --wrap-absent), or nullptr. Native-prefix
// classes: only the bytes after the native parent's part.
const uint8_t* DlcOpaqueBlob(void* obj, uint32_t* len);

typedef void (*ExtSerializeFn)(void* obj, uint8_t* ext, Serializer* s);

// Serialize bodies (classes_ser.cpp).
extern const struct NewClassDef {
  const char* name;
  const char* parent;
  uint32_t extSize;
  ExtSerializeFn ser;
  bool opaque;  // ser reads the whole wrapped body; the parent Serialize is not called
  bool nativePrefix;  // the wrapped body starts with the native parent's body (SerializeNativePrefix); blob = the rest
} kNewClasses[];
extern const int kNewClassCount;
void SerializeNativePrefix(void* obj, uint8_t* ext, Serializer* s, void(__thiscall* native)(void*, Serializer*),
                           const char* name);
bool IsDlcClass(uint32_t id);  // one of the classes registered by RegisterDlcClasses
