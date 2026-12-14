#pragma once
#include "engine.h"

// Classes added by the 360 title update that the PC exe lacks. Each one is registered with
// the ClassManager right before ClassManager::Validate. Objects are built on their nearest
// PC-native ancestor (its create fn + constructor), with a copied vtable whose Serialize /
// GetClassDesc / GetClassId slots are ours. The fields of the new classes live after the
// native object, in per-class "ext" areas.
void RegisterDlcClasses(uintptr_t classMgr);
void CheckDlcClasses();  // after Validate: logs that lookups work

typedef void (*ExtSerializeFn)(void* obj, uint8_t* ext, Serializer* s);

// Serialize bodies (classes_ser.cpp).
extern const struct NewClassDef {
  const char* name;
  const char* parent;
  uint32_t extSize;
  ExtSerializeFn ser;
  bool opaque;  // ser reads the whole wrapped body; the parent Serialize is not called
} kNewClasses[];
extern const int kNewClassCount;
bool IsDlcClass(uint32_t id);  // one of the classes registered by RegisterDlcClasses
