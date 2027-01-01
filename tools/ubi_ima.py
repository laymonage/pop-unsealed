"""Ubisoft's IMA ADPCM (codec 3 of a sound header), little-endian on the PS3 too.

  0x00  u8 version (5), 0; u16 1 at +0x0c, u16 number n of uncompressed samples per channel at +0x0e (10)
  0x10  per channel: s16 last sample, u16 step index
  0x18  unknown (0); 0x1c: n * channels samples as s16, then the nibbles: the high one of a byte first, the channels take turns

The layout follows vgmstream's decoder (decode_ubi_ima in src/coding/ima_decoder.c, https://github.com/vgmstream/vgmstream); the code is our own.
Checked with stereo sounds against the 360's audio. Mono is as in vgmstream, the Epilogue has none to check it with.

tools/native/ubi_ima.c is the fast version, used when its DLL has been built.
"""
from __future__ import annotations

import array
import ctypes
import os
import struct

STEP = (7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45, 50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209,
        230, 253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963, 1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749,
        3024, 3327, 3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623,
        27086, 29794, 32767)
NEXT = (-1, -1, -1, -1, 2, 4, 6, 8)

_lib = None
_p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "native", "ubi_ima.dll")
if os.path.exists(_p):
    _lib = ctypes.CDLL(_p)
    _lib.ubi_ima_decode.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.c_char_p]
    _lib.ubi_ima_decode.restype = None


def decode_py(src: bytes, nibbles: int, channels: int, state) -> bytes:
    out = array.array("h", bytes(2 * nibbles))
    for c in range(channels):
        x, s = state[2 * c], state[2 * c + 1]
        for i in range(c, nibbles, channels):
            v = src[i >> 1] & 15 if i & 1 else src[i >> 1] >> 4
            d = (2 * (v & 7) + 1) * STEP[s] >> 3
            x = max(-32768, x - d) if v & 8 else min(32767, x + d)
            s = min(88, max(0, s + NEXT[v & 7]))
            out[i] = x
    return out.tobytes()


def decode(data: bytes, channels: int) -> bytes:
    """-> s16le samples"""
    if data[0] != 5 or struct.unpack_from("<H", data, 12)[0] != 1:
        raise ValueError(f"Ubi IMA: unknown header {data[:16].hex()}")
    n = struct.unpack_from("<H", data, 14)[0]
    state = [v for c in range(channels) for v in struct.unpack_from("<hH", data, 16 + 4 * c)]
    start = 0x1C  # there is room for two channels, also in mono sounds
    body = start + 2 * n * channels
    if max(state[1::2]) > 88:
        raise ValueError("Ubi IMA: step index")
    src = data[body:]
    nibbles = 2 * len(src)
    if _lib is None:
        return data[start:body] + decode_py(src, nibbles, channels, state)
    out = ctypes.create_string_buffer(2 * nibbles)
    _lib.ubi_ima_decode(src, nibbles, channels, (ctypes.c_int * len(state))(*state), out)
    return data[start:body] + out.raw
