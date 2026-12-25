/* Applies one decrypted XEX delta-patch block (the entries after the 24-byte
 * block info) to a PE image, mirroring rexglue-sdk's LZXApplyDelta.
 * Build (see tools/native/build.bat): links libmspack's lzxd.c from the SDK. */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "mspack.h"
#include "lzx.h"

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

struct memfile {
  struct mspack_system sys;
  uint8_t *buf;
  off_t size, pos;
};

static int mread(struct mspack_file *h, void *b, int n) {
  struct memfile *f = (struct memfile *)h;
  off_t t = n < f->size - f->pos ? n : f->size - f->pos;
  memcpy(b, f->buf + f->pos, (size_t)t);
  f->pos += t;
  return (int)t;
}
static int mwrite(struct mspack_file *h, void *b, int n) {
  struct memfile *f = (struct memfile *)h;
  off_t t = n < f->size - f->pos ? n : f->size - f->pos;
  memcpy(f->buf + f->pos, b, (size_t)t);
  f->pos += t;
  return (int)t;
}
static void *malloc_(struct mspack_system *s, size_t n) { (void)s; return calloc(n, 1); }
static void free_(void *p) { free(p); }
static void copy_(void *s, void *d, size_t n) { memcpy(d, s, n); }

static int lzx_decompress(const uint8_t *in, size_t in_len, uint8_t *out, size_t out_len,
                          uint32_t window_size, const uint8_t *ref, size_t ref_len) {
  int bits = 0;
  while ((1u << bits) < window_size) bits++;
  struct mspack_system sys = {0};
  sys.read = mread; sys.write = mwrite; sys.alloc = malloc_; sys.free = free_; sys.copy = copy_;
  struct memfile src = {0}, dst = {0};
  src.buf = (uint8_t *)in; src.size = (off_t)in_len;
  dst.buf = out; dst.size = (off_t)out_len;
  struct lzxd_stream *z = lzxd_init(&sys, (struct mspack_file *)&src, (struct mspack_file *)&dst,
                                    bits, 0, 0x8000, (off_t)out_len, 0);
  if (!z) return 100;
  if (ref_len) {
    size_t pad = window_size - ref_len;
    memset(&z->window[0], 0, pad);
    memcpy(&z->window[pad], ref, ref_len);
    z->ref_data_size = window_size;
  }
  int r = lzxd_decompress(z, (off_t)out_len);
  lzxd_free(z);
  return r;
}

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

EXPORT int xex_apply_delta(const uint8_t *patch, size_t patch_len, uint32_t window_size,
                           uint8_t *image, size_t image_len) {
  size_t off = 0;
  while (off + 12 <= patch_len) {
    uint32_t old_addr = be32(patch + off), new_addr = be32(patch + off + 4);
    uint32_t len = be16(patch + off + 8), comp = be16(patch + off + 10);
    if (!old_addr && !new_addr && !len && !comp) break;
    if ((uint64_t)new_addr + len > image_len) return 1;
    size_t esz = 12;
    if (comp == 0) {
      memset(image + new_addr, 0, len);
    } else if (comp == 1) {
      if ((uint64_t)old_addr + len > image_len) return 1;
      memmove(image + new_addr, image + old_addr, len);
    } else {
      if (off + 12 + comp > patch_len || (uint64_t)old_addr + len > image_len) return 1;
      /* the reference window aliases the image, so copy it first */
      uint8_t *ref = malloc(len);
      memcpy(ref, image + old_addr, len);
      int r = lzx_decompress(patch + off + 12, comp, image + new_addr, len, window_size, ref, len);
      free(ref);
      if (r) return r;
      esz += comp;
    }
    off += esz;
  }
  return 0;
}
