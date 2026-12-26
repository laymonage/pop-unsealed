#include "dlc/forgeread.h"
#include "core/log.h"
#include <windows.h>
#include <cstring>

namespace {

// LZO2A (tools/native/lzo2a.c).
long Lzo2aDecompress(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstLen) {
  const uint8_t *ip = src, *ipEnd = src + srcLen;
  uint8_t *op = dst, *opEnd = dst + dstLen;
  uint32_t b = 0;
  unsigned k = 0;
#define NEED_IP(n) \
  if ((size_t)(ipEnd - ip) < (n)) return -1
#define NEEDBITS(j)              \
  if (k < (j)) {                 \
    NEED_IP(1);                  \
    b |= (uint32_t)(*ip++) << k; \
    k += 8;                      \
  }
#define DUMPBITS(j) \
  {                 \
    b >>= (j);      \
    k -= (j);       \
  }
  for (;;) {
    NEEDBITS(1);
    if (!(b & 1)) {
      DUMPBITS(1);
      NEED_IP(1);
      if (op >= opEnd) return -2;
      *op++ = *ip++;
      continue;
    }
    DUMPBITS(1);
    NEEDBITS(1);
    size_t t, off;
    if (!(b & 1)) {
      DUMPBITS(1);
      NEEDBITS(2);
      t = 2 + (b & 3);
      DUMPBITS(2);
      NEED_IP(1);
      off = 1 + (size_t)*ip++;
    } else {
      DUMPBITS(1);
      NEED_IP(2);
      t = *ip++;
      off = (t & 31) | ((size_t)*ip++ << 5);
      t >>= 5;
      if (t == 0) {
        NEED_IP(1);
        t = *ip++;
        if (t == 0) {
          t = 255;
          NEED_IP(1);
          while (*ip == 0) {
            t += 255;
            ip++;
            NEED_IP(1);
          }
          t += *ip++;
        }
        t += 9;
      } else {
        if (off == 0) break;
        t += 2;
      }
    }
    if (off > (size_t)(op - dst)) return -3;
    if ((size_t)(opEnd - op) < t) return -2;
    const uint8_t* m = op - off;
    while (t--) *op++ = *m++;
  }
  return (long)(op - dst);
#undef NEED_IP
#undef NEEDBITS
#undef DUMPBITS
}

struct File {
  HANDLE h = INVALID_HANDLE_VALUE;
  ~File() {
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
  }
  bool Open(const char* path) {
    h = CreateFileA(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    return h != INVALID_HANDLE_VALUE;
  }
  bool ReadAt(uint64_t off, void* dst, uint32_t n) {
    LARGE_INTEGER li;
    li.QuadPart = (LONGLONG)off;
    DWORD got = 0;
    return SetFilePointerEx(h, li, nullptr, FILE_BEGIN) && ReadFile(h, dst, n, &got, nullptr) && got == n;
  }
};

#pragma pack(push, 1)
struct IndexEntry {
  uint64_t offset;
  uint32_t id, size;
};
#pragma pack(pop)

struct EntryRec {
  uint64_t offset;
  uint32_t id, size;
  char name[128];
};

// Walks the forge's block list (tools/forge.py).
bool ListEntries(File& f, std::vector<EntryRec>& out) {
  uint8_t head[0x15];
  if (!f.ReadAt(0, head, sizeof head) || memcmp(head, "scimitar\0", 9)) return false;
  uint64_t hdrOff = *(uint64_t*)(head + 13);
  uint8_t hdr[40];
  if (!f.ReadAt(hdrOff, hdr, sizeof hdr)) return false;
  int64_t block = (int64_t)*(uint64_t*)(hdr + 32);
  for (int guard = 0; block > 0 && guard < 1000; guard++) {
    uint8_t bh[48];
    if (!f.ReadAt((uint64_t)block, bh, sizeof bh)) return false;
    uint32_t count = *(uint32_t*)bh;
    uint64_t idxOff = *(uint64_t*)(bh + 8);
    int64_t next = *(int64_t*)(bh + 16);
    uint64_t nameOff = *(uint64_t*)(bh + 32);
    if (count > 100000) return false;
    std::vector<IndexEntry> idx(count);
    std::vector<uint8_t> names((size_t)count * 188);
    if (count && (!f.ReadAt(idxOff, idx.data(), count * 16) || !f.ReadAt(nameOff, names.data(), (uint32_t)names.size()))) return false;
    for (uint32_t i = 0; i < count; i++) {
      EntryRec r;
      r.offset = idx[i].offset;
      r.id = idx[i].id;
      r.size = idx[i].size;
      memcpy(r.name, &names[(size_t)i * 188 + 44], 128);
      r.name[127] = 0;
      out.push_back(r);
    }
    block = next;
  }
  return true;
}

constexpr uint32_t kFileDataHeader = 0x1B8;

struct Chunk {
  uint32_t usize, csize;
  uint64_t pos;
};  // pos = file offset of the compressed data

// Parses a compressed block header at `pos`; fills chunks and returns the offset after the block.
bool ParseBlock(File& f, uint64_t pos, std::vector<Chunk>& chunks, uint64_t* end) {
  uint8_t h[17];
  if (!f.ReadAt(pos, h, sizeof h)) return false;
  if (*(uint64_t*)h != 0x1004FA9957FBAA33ull) return false;
  uint32_t n = *(uint16_t*)(h + 15);
  std::vector<uint16_t> tab(n * 2);
  if (n && !f.ReadAt(pos + 17, tab.data(), n * 4)) return false;
  uint64_t p = pos + 17 + n * 4ull;
  for (uint32_t i = 0; i < n; i++) {
    uint32_t us = tab[i * 2] ? tab[i * 2] : 0x10000, cs = tab[i * 2 + 1] ? tab[i * 2 + 1] : 0x10000;
    chunks.push_back({us, cs, p + 4});
    p += 4 + cs;
  }
  *end = p;
  return true;
}

bool DecodeChunk(File& f, const Chunk& c, uint8_t* dst) {
  std::vector<uint8_t> comp(c.csize);
  if (!f.ReadAt(c.pos, comp.data(), c.csize)) return false;
  if (c.csize == c.usize) {
    memcpy(dst, comp.data(), c.usize);
    return true;
  }
  return Lzo2aDecompress(comp.data(), c.csize, dst, c.usize) == (long)c.usize;
}

// Decodes uncompressed bytes [from, from+len) of a block.
bool DecodeRange(File& f, const std::vector<Chunk>& chunks, uint64_t from, uint64_t len, uint8_t* dst) {
  uint64_t base = 0, want = from, endWant = from + len;
  std::vector<uint8_t> tmp;
  for (const Chunk& c : chunks) {
    uint64_t cs = base, ce = base + c.usize;
    base = ce;
    if (ce <= want) continue;
    if (cs >= endWant) break;
    tmp.resize(c.usize);
    if (!DecodeChunk(f, c, tmp.data())) return false;
    uint64_t a = want > cs ? want : cs, b = endWant < ce ? endWant : ce;
    memcpy(dst + (a - from), tmp.data() + (a - cs), (size_t)(b - a));
  }
  return true;
}

}  // namespace

std::vector<uint8_t> ForgeObjects::Read(const char* path, const char* entry, uint32_t entryId, uint32_t objId) {
  std::vector<uint8_t> res;
  File f;
  std::vector<EntryRec> ents;
  if (!f.Open(path) || !ListEntries(f, ents)) return res;
  for (const EntryRec& e : ents) {
    if (entry ? strcmp(e.name, entry) : e.id != entryId) continue;
    uint8_t head[8];
    if (!f.ReadAt(e.offset, head, 8) || memcmp(head, "FILEDATA", 8)) continue;
    std::vector<Chunk> tc, dc;
    uint64_t tend, dend;
    if (!ParseBlock(f, e.offset + kFileDataHeader, tc, &tend) || !ParseBlock(f, tend, dc, &dend)) continue;
    uint64_t tsize = 0;
    for (auto& c : tc) tsize += c.usize;
    std::vector<uint8_t> table(tsize);
    if (!DecodeRange(f, tc, 0, tsize, table.data()) || tsize < 2) continue;
    uint32_t n = *(uint16_t*)table.data();
    uint64_t off = 0;
    for (uint32_t i = 0; i < n && 2 + 8ull * (i + 1) <= tsize; i++) {
      uint32_t id = *(uint32_t*)&table[2 + 8 * i], size = *(uint32_t*)&table[2 + 8 * i + 4];
      if (id == objId) {
        res.resize(size);
        if (!DecodeRange(f, dc, off, size, res.data())) res.clear();
        return res;
      }
      off += size;
    }
  }
  return res;
}

std::vector<ForgeObjects::EntryInfo> ForgeObjects::List(const char* path, const char* prefix) {
  std::vector<EntryInfo> res;
  File f;
  std::vector<EntryRec> ents;
  if (!f.Open(path) || !ListEntries(f, ents)) return res;
  for (const EntryRec& e : ents)
    if (!strncmp(e.name, prefix, strlen(prefix))) {
      EntryInfo i;
      memcpy(i.name, e.name, sizeof i.name);
      i.id = e.id;
      res.push_back(i);
    }
  return res;
}
