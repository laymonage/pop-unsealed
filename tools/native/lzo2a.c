/* LZO2A decompressor for Scimitar compressed blocks.
 * Build: clang -O2 -shared -o lzo2a.dll lzo2a.c
 * Returns number of bytes written, or a negative error code. */
#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif

EXPORT long lzo2a_decompress(const uint8_t *src, size_t src_len, uint8_t *dst, size_t dst_len) {
  const uint8_t *ip = src, *ip_end = src + src_len;
  uint8_t *op = dst, *op_end = dst + dst_len;
  uint32_t b = 0;
  unsigned k = 0;
#define NEED_IP(n) if ((size_t)(ip_end - ip) < (n)) return -1
#define NEEDBITS(j) if (k < (j)) { NEED_IP(1); b |= (uint32_t)(*ip++) << k; k += 8; }
#define DUMPBITS(j) { b >>= (j); k -= (j); }
  for (;;) {
    NEEDBITS(1);
    if (!(b & 1)) {
      DUMPBITS(1);
      NEED_IP(1);
      if (op >= op_end) return -2;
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
          while (*ip == 0) { t += 255; ip++; NEED_IP(1); }
          t += *ip++;
        }
        t += 9;
      } else {
        if (off == 0) break; /* end of stream */
        t += 2;
      }
    }
    if (off > (size_t)(op - dst)) return -3;
    if ((size_t)(op_end - op) < t) return -2;
    const uint8_t *m = op - off;
    while (t--) *op++ = *m++;
  }
  return (long)(op - dst);
}
