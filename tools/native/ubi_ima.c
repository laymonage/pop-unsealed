/* Ubisoft's IMA ADPCM, stereo or mono: see tools/ubi_ima.py */
#include <stddef.h>

static const short STEP[89] = {
    7,    8,    9,    10,   11,   12,   13,   14,   16,   17,   19,   21,   23,    25,    28,    31,    34,    37,    41,    45,    50,    55,    60,
    66,   73,   80,   88,   97,   107,  118,  130,  143,  157,  173,  190,  209,   230,   253,   279,   307,   337,   371,   408,   449,   494,   544,
    598,  658,  724,  796,  876,  963,  1060, 1166, 1282, 1411, 1552, 1707, 1878,  2066,  2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,
    5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};
static const signed char NEXT[8] = {-1, -1, -1, -1, 2, 4, 6, 8};

/* nibbles: the high one of a byte first, the channels take turns; state: last sample and step index of each channel */
__declspec(dllexport) void ubi_ima_decode(const unsigned char* src, size_t nibbles, int channels, int* state, short* out) {
    for (size_t i = 0; i < nibbles; i++) {
        int* s = state + 2 * (i % channels);
        int v = i & 1 ? src[i >> 1] & 15 : src[i >> 1] >> 4;
        int d = (2 * (v & 7) + 1) * STEP[s[1]] >> 3;
        int x = s[0] + (v & 8 ? -d : d), n = s[1] + NEXT[v & 7];
        s[0] = x < -32768 ? -32768 : x > 32767 ? 32767 : x;
        s[1] = n < 0 ? 0 : n > 88 ? 88 : n;
        out[i] = (short)s[0];
    }
}
