#pragma once
#include <cstdint>

// Engine addresses for the running build (Steam 2008-11-18 or GOG 2008-11-12), see
// notes/pc_engine_map.md for what each one is. Resolved once by ResolveEngine().
struct Engine {
  const char* build;
  // functions
  uintptr_t RegisterClassFn;   // thiscall(ClassMgr, ClassDesc*)
  uintptr_t Validate;          // thiscall(ClassMgr)
  uintptr_t ValidateCallSite;  // `call Validate` inside RegisterClasses
  uintptr_t ReadObject;        // thiscall(Serializer, Obj**)
  uintptr_t CreateObject;      // thiscall(ClassMgr, classId, objId)
  uintptr_t ReadU32s;          // thiscall(Serializer, u32* dst, count)
  uintptr_t Refill;            // thiscall(Serializer)
  uintptr_t ClassAlloc;        // thiscall(ClassMgr, align, size)  (0x4E9D70)
  // globals
  uintptr_t ClassMgr;   // static object
  uintptr_t ObjMgrPtr;  // [ObjMgrPtr] = object manager
};
extern Engine E;

bool ResolveEngine();
uintptr_t Sym(const char* name);  // any symbol from sigs_generated.h

// A handle has two counters: +8 (low 24 bits) keeps its object loaded, +4 only keeps the handle. LoadedObj_GetHandleById raises +8 and
// needs this; LoadedObj_HandleOf and LoadedObj_GetHandle raise +4 and need the engine's Handle_Release.
void ReleaseLoaded(void*& handle);

// Serializer layout (same as 360): +0x0C buf base, +0x10 cur, +0x14 end, +0x18 stream,
// +0x1C payload size, +0x2C stream bytes not yet buffered.
struct Serializer {
  uint8_t pad0[0x0C];
  uint8_t* base;
  uint8_t* cur;
  uint8_t* end;
  void* stream;
  uint32_t payloadSize;
  uint8_t pad20[0x0C];
  uint32_t left;
};
static_assert(sizeof(Serializer) == 0x30);

// ClassDesc (0x80 bytes), see pc_engine_map.md section 1.
struct ClassDesc {
  void* fields;         // +00
  uint32_t fieldCount;  // +04 (u16)
  void* aux[6];         // +08..+1C
  const char* name;     // +20
  uint32_t parentId;    // +24
  uint32_t id;          // +28
  uint32_t size;        // +2C
  uint32_t flags;       // +30
  uint32_t r34;         // +34
  uint32_t r38;         // +38 = -1
  void* rt3c;           // +3C runtime: fields copy
  ClassDesc* parent;    // +40 runtime
  uint32_t rt44[7];     // +44..+5C
  uint32_t index;       // +60
  uint32_t range;       // +64 = 0x7FFF7FFF
  void* create;         // +68 cdecl Obj*(u32 objId, void* mem)
  void* cb[4];          // +6C..+78
  uint32_t align;       // +7C (u8)
};
static_assert(sizeof(ClassDesc) == 0x80);

ClassDesc* FindClass(uint32_t id);  // linear search of the ClassManager map

// Serializer helpers.
void SerRead(Serializer* s, void* dst, uint32_t n);
uint32_t SerPos(Serializer* s);  // bytes of the payload consumed so far
template <class T>
T SerGet(Serializer* s) {
  T v;
  SerRead(s, &v, sizeof v);
  return v;
}
void* SerReadObject(Serializer* s, void** out);
