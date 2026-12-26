#include "dlc/classes.h"
#include "core/log.h"
#include <windows.h>
#include <cstdlib>
#include <cstring>
#include <utility>

namespace {

uint32_t Crc32(const char* s) {
  uint32_t c = 0xFFFFFFFFu;
  for (; *s; s++) {
    c ^= (uint8_t)*s;
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1)));
  }
  return ~c;
}

constexpr int kMax = 64;
constexpr int kVtSlots = 96;  // copied from the native vtable; we override 2, 5, 6

struct NewClass {
  const NewClassDef* def;
  uint32_t id, parentId;
  NewClass* parentNew;    // parent if it is also one of ours
  ClassDesc* native;      // nearest PC-native ancestor
  ClassDesc* creator;     // class whose create fn builds our object (native, or smallest concrete child if native is abstract)
  uint32_t extOff, size;  // our ext area offset, total object size
  ClassDesc desc;
  void* vtable[kVtSlots];
  void* nativeSerialize;
  bool vtReady;
};
NewClass g_cls[kMax];
int g_count;

struct VirtualOverride {
  const char* cls;
  int slot;
  void* fn;
  void** native;
};
VirtualOverride g_vover[16];
int g_vcount;

typedef void*(__cdecl* CreateFn)(uint32_t objId, void* mem);
typedef void*(__thiscall* AllocFn)(uintptr_t mgr, uint32_t align, uint32_t size);
typedef void(__thiscall* SerializeFn)(void* obj, Serializer* s);
typedef void(__thiscall* RegisterFn)(uintptr_t mgr, ClassDesc* d);

void SerializeChain(NewClass& c, void* obj, Serializer* s) {
  if (c.def->nativePrefix) {
    SerializeNativePrefix(obj, (uint8_t*)obj + c.extOff, s, (SerializeFn)c.nativeSerialize, c.def->name);
    return;
  }
  if (c.def->opaque) {
    c.def->ser(obj, (uint8_t*)obj + c.extOff, s);
    return;
  }
  if (c.parentNew) SerializeChain(*c.parentNew, obj, s);
  else ((SerializeFn)c.nativeSerialize)(obj, s);
  if (c.def->ser) c.def->ser(obj, (uint8_t*)obj + c.extOff, s);
}

template <int I>
void __fastcall SerializeThunk(void* obj, void*, Serializer* s) {
  SerializeChain(g_cls[I], obj, s);
}
template <int I>
ClassDesc* __fastcall GetDescThunk(void*, void*) {
  return &g_cls[I].desc;
}
template <int I>
uint32_t __fastcall GetIdThunk(void*, void*) {
  return g_cls[I].id;
}

// Same two steps as the engine's own create fns (e.g. 0x44AC30) when mem == NULL: raw alloc with
// 0x522AC0(size, align, heap) then the memory tracker (vtbl+4, thiscall, 8 args, callee pops).
typedef void*(__cdecl* RawAllocFn)(uint32_t size, uint32_t align, uint32_t heap);
typedef void*(__thiscall* TrackFn)(void* t, uint32_t kind, uint32_t size, void* p, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
void* AllocObject(uint32_t size, uint32_t align) {
  void* p = ((RawAllocFn)Sym("Alloc2"))(size, align, *(uint32_t*)Sym("g_ObjHeap"));
  void* t = **(void***)Sym("g_MemTracker");
  return ((TrackFn)(*(void***)t)[1])(t, 2, size, p, 0, 0, 0, 0, 0);
}

template <int I>
void* __cdecl CreateThunk(uint32_t objId, void* mem) {
  NewClass& c = g_cls[I];
  if (!mem) mem = AllocObject(c.size, c.desc.align);
  memset(mem, 0, c.size);
  void* obj = ((CreateFn)c.creator->create)(objId, mem);
  if (!obj) return obj;
  if (c.creator != c.native && c.creator->size > c.native->size)  // drop the borrowed child's own fields
    memset((uint8_t*)obj + c.native->size, 0, c.creator->size - c.native->size);
  if (!c.vtReady) {
    void** nvt = *(void***)obj;
    memcpy(c.vtable, nvt, sizeof c.vtable);
    c.nativeSerialize = nvt[2];
    c.vtable[2] = (void*)&SerializeThunk<I>;
    c.vtable[5] = (void*)&GetDescThunk<I>;
    c.vtable[6] = (void*)&GetIdThunk<I>;
    for (int k = 0; k < g_vcount; k++)
      if (!strcmp(g_vover[k].cls, c.def->name)) {
        if (g_vover[k].native) *g_vover[k].native = c.vtable[g_vover[k].slot];
        c.vtable[g_vover[k].slot] = g_vover[k].fn;
      }
    c.vtReady = true;
  }
  *(void***)obj = c.vtable;
  return obj;
}

template <int... I>
void* const* MakeCreates(std::integer_sequence<int, I...>) {
  static void* const arr[] = {(void*)&CreateThunk<I>...};
  return arr;
}
void* const* kCreates = MakeCreates(std::make_integer_sequence<int, kMax>{});

}  // namespace

void OverrideDlcVirtual(const char* cls, int slot, void* fn, void** native) {
  if (g_vcount < (int)(sizeof g_vover / sizeof g_vover[0])) g_vover[g_vcount++] = {cls, slot, fn, native};
}

const uint8_t* DlcOpaqueBlob(void* obj, uint32_t* len) {
  void** vt = *(void***)obj;
  for (int i = 0; i < kNewClassCount && i < kMax; i++) {
    NewClass& c = g_cls[i];
    if (c.vtReady && vt == c.vtable && c.def->opaque) {
      auto* e = (uint32_t*)((uint8_t*)obj + c.extOff);
      *len = e[0];
      return (const uint8_t*)e[1];
    }
  }
  *len = 0;
  return nullptr;
}

void RegisterDlcClasses(uintptr_t classMgr) {
  for (int i = 0; i < kNewClassCount && i < kMax; i++) {
    NewClass& c = g_cls[i];
    c.def = &kNewClasses[i];
    c.id = Crc32(c.def->name);
    // "#<id>:<template>" = root class (parent id 1/2) built on a PC template class.
    const char* tmpl = nullptr;
    if (c.def->parent[0] == '#') {
      c.parentId = strtoul(c.def->parent + 1, nullptr, 10);
      tmpl = strchr(c.def->parent, ':') + 1;
    } else {
      c.parentId = Crc32(c.def->parent);
    }
    if (FindClass(c.id)) {
      Log("class %s already registered, skipping", c.def->name);
      continue;
    }
    uint32_t parentSize = 0;
    for (int j = 0; j < i; j++)
      if (g_cls[j].id == c.parentId) c.parentNew = &g_cls[j];
    if (c.parentNew) {
      c.native = c.parentNew->native;
      parentSize = c.parentNew->size;
    } else {
      c.native = FindClass(tmpl ? Crc32(tmpl) : c.parentId);
      if (!c.native) {
        Log("class %s: parent %s not found, skipping", c.def->name, c.def->parent);
        continue;
      }
      parentSize = c.native->size;
    }
    c.creator = c.native;
    if (!c.native->create) {
      // Abstract PC class (no create fn): borrow the smallest concrete child's constructor.
      struct Entry {
        uint32_t id;
        ClassDesc* d;
      };
      auto* data = *(Entry**)(classMgr + 8);
      uint32_t n = *(uint32_t*)(classMgr + 12) & 0x3fff;
      ClassDesc* best = nullptr;
      for (uint32_t k = 0; k < n; k++) {
        ClassDesc* d = data[k].d;
        if (d->parentId == c.native->id && d->create && (!best || d->size < best->size)) best = d;
      }
      if (!best) {
        Log("class %s: native %s is abstract and has no concrete child, skipping", c.def->name, c.native->name);
        continue;
      }
      c.creator = best;
    }
    c.extOff = (parentSize + 3) & ~3u;
    c.size = c.extOff + ((c.def->extSize + 3) & ~3u);
    if (c.creator != c.native && c.creator->size > c.size) c.size = c.creator->size;

    ClassDesc& d = c.desc;
    memset(&d, 0, sizeof d);
    d.name = c.def->name;
    d.parentId = c.parentId;
    d.id = c.id;
    d.size = c.size;
    d.flags = c.native->flags;
    d.r38 = 0xFFFFFFFF;
    d.range = 0x7FFF7FFF;
    d.create = (void*)kCreates[i];
    d.align = c.native->align;
    ((RegisterFn)E.RegisterClassFn)(classMgr, &d);
    g_count++;
    Log("registered %-26s id=%08x parent=%-22s native=%s size=%u ext@%u%s%s", c.def->name, c.id, c.def->parent, c.native->name, c.size,
        c.extOff, c.creator != c.native ? " via " : "", c.creator != c.native ? c.creator->name : "");
  }
}

void CheckDlcClasses() {
  // The map must be sorted by id after Validate, or the engine's binary search misses us.
  struct Entry {
    uint32_t id;
    ClassDesc* d;
  };
  auto* data = *(Entry**)(E.ClassMgr + 8);
  uint32_t n = *(uint32_t*)(E.ClassMgr + 12) & 0x3fff;
  bool sorted = true;
  for (uint32_t i = 1; i < n; i++)
    if (data[i - 1].id > data[i].id) sorted = false;
  int ok = 0;
  for (int i = 0; i < kNewClassCount; i++) {
    ClassDesc* d = FindClass(g_cls[i].id);
    if (d == &g_cls[i].desc && (d->parent || g_cls[i].parentId <= 2)) ok++;
    else Log("check: %s desc=%p parent=%p", kNewClasses[i].name, d, d ? d->parent : nullptr);
  }
  Log("after Validate: %u classes, sorted=%d, ours linked %d/%d", n, sorted, ok, kNewClassCount);
}

bool IsDlcClass(uint32_t id) {
  for (int i = 0; i < kNewClassCount && i < kMax; i++)
    if (g_cls[i].def && g_cls[i].size && g_cls[i].id == id) return true;
  return false;
}
