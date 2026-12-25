// Force DLC forge entries through the game's load-on-demand path so that every DLC
// object gets deserialized (and recorded by src/serial_trace.cpp).
//
// Opt-in: UNSEALED_LOAD_DLC_ENTRIES=all | <forge>:<a>-<b>[,<forge>:<i>...]
//   <forge> = DLCWorld | DLCWorld_Ext | lod_dlc  (Data360_<forge>.forge)
//   indices are forge-relative, in tools/forge.py order (0 = GlobalMetaFile)
//   e.g. UNSEALED_LOAD_DLC_ENTRIES=DLCWorld:2-5,lod_dlc:1-13
// Optional: UNSEALED_DLC_DIR (default assets/epilogue, relative to the cwd) for the
// forge index; UNSEALED_LOAD_DLC_DELAY seconds after the DLCWorld entry loaded (default 5).
// Needs UNSEALED_AUTOSTART_DLC=1 + the DLCWorld command line (see dlc_boot.cpp).
//
// Mechanism (guest, title-updated default.xex):
//   sub_82A0F1E8(slot, forgeId, r5, entryId, r7=0x82DDD7F8, cb=0, cbctx=0, 0)
//     = the engine's "request forge entry" call (used by world-section streaming,
//       sub_82396688, and DLC load-on-demand, sub_82441B28). It queues a request on
//       the loader [0x82E31CE0] via the forge registry [0x82E33D60] vt+140; the
//       loader thread sub_82A14400 then runs sub_829B92B0(entryId, slot, forgeId, r5),
//       the normal entry loader (FILEDATA -> sub_82A10BC0 object loop).
//   forgeId = registry id of the forge (registry array at [0x82E33D60]+164, element
//       +4 id, +8 forge object holding the path); resolved here by file name.
// Requests are issued one at a time from the main thread (hook on the per-frame
// world update sub_823B71C8); the next one goes out after sub_829B92B0 returns.

#include "generated/default/recomp_funcs.h"

#include <rex/ppc/hook.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace {

constexpr u32 kRegistry = 0x82E33D60;
constexpr u32 kRequestCtx = 0x82DDD7F8;
constexpr u32 kDlcWorldEntry = 0x60AE0000;

struct Job {
  std::string forge;  // DLCWorld, lod_dlc, ...
  u32 index, id;
  std::string name;
};

u32 Be32(u8* base, u32 addr) {
  u32 v;
  std::memcpy(&v, base + addr, 4);
  return __builtin_bswap32(v);
}

std::vector<std::pair<u32, std::string>> ReadForgeIndex(const std::string& path) {
  std::vector<std::pair<u32, std::string>> out;
  std::FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) return out;
  auto rd = [&](uint64_t off, void* dst, size_t n) {
    return _fseeki64(f, static_cast<long long>(off), SEEK_SET) == 0 && std::fread(dst, 1, n, f) == n;
  };
  char magic[9];
  uint64_t hdr = 0, block = 0;
  if (rd(0, magic, 9) && std::memcmp(magic, "scimitar", 9) == 0 && rd(0x0D, &hdr, 8) && rd(hdr + 32, &block, 8)) {
    while (block && block != ~0ull) {
      uint8_t bh[48];
      if (!rd(block, bh, 48)) break;
      uint32_t count;
      uint64_t idx, name_off;
      int64_t next;
      std::memcpy(&count, bh, 4);
      std::memcpy(&idx, bh + 8, 8);
      std::memcpy(&next, bh + 16, 8);
      std::memcpy(&name_off, bh + 32, 8);
      for (uint32_t i = 0; i < count; ++i) {
        uint8_t ie[16], ne[188];
        if (!rd(idx + 16ull * i, ie, 16) || !rd(name_off + 188ull * i, ne, 188)) break;
        uint32_t id;
        std::memcpy(&id, ie + 8, 4);
        out.emplace_back(id, std::string(reinterpret_cast<char*>(ne + 44), strnlen(reinterpret_cast<char*>(ne + 44), 128)));
      }
      block = static_cast<uint64_t>(next);
    }
  }
  std::fclose(f);
  return out;
}

std::vector<Job> ParseSpec(const char* spec) {
  const char* dir_env = std::getenv("UNSEALED_DLC_DIR");
  std::string dir = dir_env && *dir_env ? dir_env : "assets/epilogue";
  const char* forges[] = {"DLCWorld", "DLCWorld_Ext", "lod_dlc"};
  std::vector<Job> jobs;
  auto add = [&](const std::string& forge, u32 lo, u32 hi) {
    auto idx = ReadForgeIndex(dir + "/Data360_" + forge + ".forge");
    if (idx.empty()) REXLOG_INFO("dlcent: cannot read forge index {}/Data360_{}.forge", dir, forge);
    for (u32 i = lo; i <= hi && i < idx.size(); ++i) jobs.push_back({forge, i, idx[i].first, idx[i].second});
  };
  std::string s = spec;
  if (s == "all") {
    for (auto* f : forges) add(f, 1, 0xFFFF);  // index 0 is GlobalMetaFile (not FILEDATA)
    return jobs;
  }
  size_t pos = 0;
  while (pos < s.size()) {
    size_t end = s.find(',', pos);
    std::string item = s.substr(pos, end == std::string::npos ? std::string::npos : end - pos);
    pos = end == std::string::npos ? s.size() : end + 1;
    size_t colon = item.find(':');
    if (colon == std::string::npos) continue;
    std::string forge = item.substr(0, colon), range = item.substr(colon + 1);
    u32 lo = 0, hi = 0xFFFF;
    if (range != "all" && range != "*") {
      size_t dash = range.find('-');
      lo = static_cast<u32>(std::strtoul(range.c_str(), nullptr, 10));
      hi = dash == std::string::npos ? lo : static_cast<u32>(std::strtoul(range.c_str() + dash + 1, nullptr, 10));
    }
    add(forge, lo, hi);
  }
  return jobs;
}

// Registry id of the forge whose path contains "Data360_<forge>.forge" (latest registration wins).
u32 ForgeId(u8* base, const std::string& forge) {
  u32 reg = Be32(base, kRegistry);
  if (!reg) return 0;
  std::string needle = "data360_" + forge + ".forge";
  for (auto& c : needle) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  u32 arr = Be32(base, reg + 164), n = ((Be32(base, reg + 168) >> 16) & 0xFFFC) / 4, best = 0;
  for (u32 i = 0; i < n; ++i) {
    u32 e = Be32(base, arr + i * 4), obj = Be32(base, e + 8);
    if (!obj) continue;
    std::string hay(reinterpret_cast<const char*>(base + obj), 0x200);
    for (auto& c : hay) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    size_t p = hay.find(needle);
    // Reject longer names that merely contain the needle's tail (e.g. _DLCWorld_Ext vs _DLCWorld).
    if (p != std::string_view::npos && (p == 0 || hay[p - 1] == '\\' || hay[p - 1] == ':' || hay[p - 1] == '/')) {
      u32 id = Be32(base, e + 4);
      if (id > best) best = id;
    }
  }
  return best;
}

std::mutex g_mutex;
std::vector<Job> g_jobs;
size_t g_next = 0;
bool g_inited = false, g_enabled = false;
std::atomic<u32> g_inflight{0};  // entry id of the outstanding request
std::atomic<bool> g_world_loaded{false};
std::chrono::steady_clock::time_point g_ready_at, g_issued_at;
int g_ok = 0, g_fail = 0;

}  // namespace

// Entry loader (loader thread): sub_829B92B0(entryId, slot, forgeId, r5).
REX_HOOK_RAW(sub_829B92B0) {
  u32 entry = ctx.r3.u32, forge = ctx.r5.u32;
  auto t0 = std::chrono::steady_clock::now();
  __imp__sub_829B92B0(ctx, base);
  if (entry == kDlcWorldEntry && !g_world_loaded.exchange(true)) {
    const char* d = std::getenv("UNSEALED_LOAD_DLC_DELAY");
    std::lock_guard lock(g_mutex);
    g_ready_at = std::chrono::steady_clock::now() + std::chrono::seconds(d && *d ? std::atoi(d) : 5);
  }
  if (g_inflight.load() == entry) {
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    REXLOG_INFO("dlcent: loaded entry {:08X} from forge {} (ret={:08X}, {} ms)", entry, forge, ctx.r3.u32, ms);
    g_inflight.store(0);
  }
}

// Per-frame world update on the main thread: drive the queue.
REX_HOOK_RAW(sub_823B71C8) {
  __imp__sub_823B71C8(ctx, base);
  if (!g_inited) {
    g_inited = true;
    const char* spec = std::getenv("UNSEALED_LOAD_DLC_ENTRIES");
    if (spec && *spec) {
      g_jobs = ParseSpec(spec);
      g_enabled = !g_jobs.empty();
      REXLOG_INFO("dlcent: spec '{}' -> {} entries", spec, g_jobs.size());
    }
  }
  if (!g_enabled || !g_world_loaded.load()) return;
  auto now = std::chrono::steady_clock::now();
  {
    std::lock_guard lock(g_mutex);
    if (now < g_ready_at) return;
  }
  if (u32 cur = g_inflight.load()) {
    if (now - g_issued_at > std::chrono::seconds(20)) {
      REXLOG_INFO("dlcent: entry {:08X} not loaded within 20 s (no sub_829B92B0 call: already resident or rejected)", cur);
      ++g_fail;
      g_inflight.store(0);
    }
    return;
  }
  if (g_next > 0 && g_ok + g_fail < static_cast<int>(g_next)) ++g_ok;
  if (g_next >= g_jobs.size()) {
    REXLOG_INFO("dlcent: all {} forced entries issued ({} loaded, {} failed)", g_jobs.size(), g_ok, g_fail);
    g_enabled = false;
    return;
  }
  const Job& j = g_jobs[g_next++];
  if (j.id == kDlcWorldEntry) {  // the world entry itself is loaded at boot; a second request is a no-op
    REXLOG_INFO("dlcent: [{}/{}] {}:{} id={:08X} '{}' skipped, loaded at boot", g_next, g_jobs.size(), j.forge, j.index,
                j.id, j.name);
    ++g_ok;
    return;
  }
  u32 fid = ForgeId(base, j.forge);
  if (!fid) {
    REXLOG_INFO("dlcent: [{}/{}] {}:{} {:08X} '{}' SKIPPED, forge not registered", g_next, g_jobs.size(), j.forge,
                j.index, j.id, j.name);
    ++g_fail;
    return;
  }
  REXLOG_INFO("dlcent: [{}/{}] request {}:{} id={:08X} '{}' forge id {}", g_next, g_jobs.size(), j.forge, j.index, j.id,
              j.name, fid);
  g_inflight.store(j.id);
  g_issued_at = now;
  rex::ppc::Call<void>(ctx, base, sub_82A0F1E8, 1u, fid, 0u, j.id, kRequestCtx, 0u, 0u, 0u);
}
