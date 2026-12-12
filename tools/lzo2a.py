"""LZO2A codec as used by Scimitar compressed blocks (compression type 2).

Pure-Python reference implementation; tools/native/lzo2a.c provides a fast
version that is used automatically when its DLL has been built.
"""
from __future__ import annotations

import ctypes
import os

_HERE = os.path.dirname(os.path.abspath(__file__))
_lib = None
for _name in ("lzo2a.dll", "liblzo2a.so", "liblzo2a.dylib"):
    _p = os.path.join(_HERE, "native", _name)
    if os.path.exists(_p):
        _lib = ctypes.CDLL(_p)
        _lib.lzo2a_decompress.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_char_p, ctypes.c_size_t]
        _lib.lzo2a_decompress.restype = ctypes.c_long
        break


def decompress_py(src: bytes, out_len: int) -> bytes:
    out = bytearray()
    ip = 0
    b = 0  # bit buffer
    k = 0  # bits in buffer
    n = len(src)

    def needbits(j):
        nonlocal b, k, ip
        if k < j:
            b |= src[ip] << k
            ip += 1
            k += 8

    while True:
        needbits(1)
        if not (b & 1):
            b >>= 1; k -= 1
            out.append(src[ip]); ip += 1
            continue
        b >>= 1; k -= 1
        needbits(1)
        if not (b & 1):
            b >>= 1; k -= 1
            needbits(2)
            t = 2 + (b & 3)
            b >>= 2; k -= 2
            m = len(out) - 1 - src[ip]; ip += 1
            for _ in range(t):
                out.append(out[m]); m += 1
        else:
            b >>= 1; k -= 1
            t = src[ip]; ip += 1
            off = (t & 31) | (src[ip] << 5); ip += 1
            t >>= 5
            m = len(out) - off
            if t == 0:
                # long match: length byte (+255 per leading zero byte) + 9
                t = src[ip]; ip += 1
                if t == 0:
                    t = 255
                    while src[ip] == 0:
                        t += 255; ip += 1
                    t += src[ip]; ip += 1
                t += 9
            else:
                if off == 0:
                    break
                t += 2
            if m < 0:
                raise ValueError("match before start of output")
            for _ in range(t):
                out.append(out[m]); m += 1
        if ip > n:
            raise ValueError("input overrun")
    if len(out) != out_len:
        raise ValueError(f"size mismatch: got {len(out)} expected {out_len}")
    return bytes(out)


def decompress(src: bytes, out_len: int) -> bytes:
    if _lib is None:
        return decompress_py(src, out_len)
    dst = ctypes.create_string_buffer(out_len)
    r = _lib.lzo2a_decompress(src, len(src), dst, out_len)
    if r != out_len:
        raise ValueError(f"lzo2a: result {r}, expected {out_len}")
    return dst.raw


def compress_literal(src: bytes) -> bytes:
    """Encode src as an all-literal LZO2A stream (valid, ~12.5% larger)."""
    out = bytearray()
    for i in range(0, len(src), 8):
        out.append(0)
        out += src[i:i + 8]
    # end marker: bits '1','1' then M2 with t!=0 and offset 0
    pad = (-len(src)) % 8  # unused control bits in the last control byte
    if pad:
        ctl_pos = len(out) - (8 - pad) - 1
        bit = 8 - pad
        out[ctl_pos] |= 1 << bit
        if pad >= 2:
            out[ctl_pos] |= 1 << (bit + 1)
        else:
            out.append(0b1)
    else:
        out.append(0b11)
    out += bytes([0x20, 0x00])
    return bytes(out)
