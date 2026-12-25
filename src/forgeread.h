#pragma once
#include <cstdint>
#include <vector>

// Minimal read-only access to the objects inside a converted DLC forge (tools/forge.py + tools/datafile.py):
// the DLL needs a few DLC data tables (localization strings, dialogue -> subtitle map) that the engine never
// loads on its own, because the 360 objects that reference them (DLC addons) are opaque blobs on PC.
struct ForgeObjects {
  // Raw bytes of object `id` (the serialized body, starting with the class id) in the forge entry named `entry`,
  // or the entry with id `entryId` when entry == nullptr. Empty vector when not found.
  static std::vector<uint8_t> Read(const char* forgePath, const char* entry, uint32_t entryId, uint32_t objId);
  // Names of the forge entries that start with `prefix` (e.g. "LocalizationPackage_"), with their entry ids.
  struct EntryInfo {
    char name[128];
    uint32_t id;
  };
  static std::vector<EntryInfo> List(const char* forgePath, const char* prefix);
};
