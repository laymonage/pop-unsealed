"""Minimal XEX2 decoder (encrypted + basic compression only) -> raw PE image.

Usage: python xex.py default.xex out.pe
AES comes from Windows CNG (bcrypt.dll) so no third-party packages are needed.
"""
import ctypes
import struct
import sys

RETAIL_KEY = bytes.fromhex("20B185A59D28FDC340583FBB0896BF91")
DEVKIT_KEY = bytes(16)


def _aes(key: bytes, data: bytes, mode: str) -> bytes:
    bc = ctypes.WinDLL("bcrypt")
    alg = ctypes.c_void_p()
    assert bc.BCryptOpenAlgorithmProvider(ctypes.byref(alg), ctypes.c_wchar_p("AES"), None, 0) == 0
    chain = "ChainingModeCBC" if mode == "cbc" else "ChainingModeECB"
    v = ctypes.create_unicode_buffer(chain)
    assert bc.BCryptSetProperty(alg, ctypes.c_wchar_p("ChainingMode"), v, ctypes.sizeof(v), 0) == 0
    hkey = ctypes.c_void_p()
    kb = ctypes.create_string_buffer(key, 16)
    assert bc.BCryptGenerateSymmetricKey(alg, ctypes.byref(hkey), None, 0, kb, 16, 0) == 0
    iv = ctypes.create_string_buffer(16) if mode == "cbc" else None
    src = ctypes.create_string_buffer(data, len(data))
    dst = ctypes.create_string_buffer(len(data))
    n = ctypes.c_ulong()
    r = bc.BCryptDecrypt(hkey, src, len(data), None, iv, 16 if iv else 0, dst, len(data), ctypes.byref(n), 0)
    assert r == 0, hex(r & 0xFFFFFFFF)
    bc.BCryptDestroyKey(hkey)
    bc.BCryptCloseAlgorithmProvider(alg, 0)
    return dst.raw[: n.value]


def decode(d: bytes, key: bytes = RETAIL_KEY) -> bytes:
    magic, flags, pe_off, _, sec_off, nopt = struct.unpack_from(">4sIIIII", d, 0)
    assert magic == b"XEX2"
    opts = dict(struct.unpack_from(">II", d, 24 + 8 * i) for i in range(nopt))
    ff = opts[0x3FF]
    ff_size, enc, comp = struct.unpack_from(">IHH", d, ff)
    if comp != 1:
        raise NotImplementedError(f"compression type {comp}")
    image_size = struct.unpack_from(">I", d, sec_off + 4)[0]
    aes_key = d[sec_off + 0x150: sec_off + 0x160]
    payload = d[pe_off:]
    if enc:
        session = _aes(key, aes_key, "ecb")
        payload = _aes(session, payload[: len(payload) & ~15], "cbc")
    blocks = [struct.unpack_from(">II", d, ff + 8 + 8 * i) for i in range((ff_size - 8) // 8)]
    out = bytearray()
    p = 0
    for data_size, zero_size in blocks:
        out += payload[p:p + data_size]
        out += bytes(zero_size)
        p += data_size
    out = bytes(out[:image_size]).ljust(image_size, b"\0")
    if out[:2] != b"MZ":
        raise ValueError("decoded image is not a PE (wrong key?)")
    return out


def _info(d: bytes):
    magic, flags, pe_off, _, sec_off, nopt = struct.unpack_from(">4sIIIII", d, 0)
    opts = dict(struct.unpack_from(">II", d, 24 + 8 * i) for i in range(nopt))
    return pe_off, sec_off, opts


def apply_patch(base_xex: bytes, image: bytes, patch_xex: bytes, key: bytes = RETAIL_KEY) -> bytes:
    """Apply a title-update delta (.xexp) to the decoded base image."""
    import hashlib
    import os

    _, bsec, _ = _info(base_xex)
    base_session = _aes(key, base_xex[bsec + 0x150: bsec + 0x160], "ecb")
    pe_off, sec, opts = _info(patch_xex)
    ff = opts[0x3FF]
    ff_size, enc, comp = struct.unpack_from(">IHH", patch_xex, ff)
    if comp != 3:
        raise ValueError(f"not a delta patch (compression {comp})")
    window_size, block_size = struct.unpack_from(">II", patch_xex, ff + 8)
    expected = patch_xex[ff + 16: ff + 36]
    desc = opts[0x5FF]
    desc_size = struct.unpack_from(">I", patch_xex, desc)[0]
    image_key_source = patch_xex[desc + 32: desc + 48]
    tgt_headers, dh_src_off, dh_src_size, dh_tgt_off = struct.unpack_from(">IIII", patch_xex, desc + 48)
    di_src_off, di_src_size, di_tgt_off = struct.unpack_from(">III", patch_xex, desc + 64)

    lib = ctypes.CDLL(os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "native", "xexdelta.dll"))
    lib.xex_apply_delta.argtypes = [ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint32, ctypes.c_void_p, ctypes.c_size_t]

    # 1. header delta -> new header, whose aes_key yields the new session key
    base_hdr_size = struct.unpack_from(">I", base_xex, 8)[0]
    target_size = tgt_headers or dh_tgt_off + dh_src_size
    hdr = bytearray(base_xex[:base_hdr_size].ljust(target_size, b"\0"))
    if dh_src_off:
        hdr[dh_tgt_off: dh_tgt_off + dh_src_size] = base_xex[dh_src_off: dh_src_off + dh_src_size]
    if target_size < len(hdr):
        hdr[target_size:] = bytes(len(hdr) - target_size)
    info = patch_xex[desc + 76: desc + desc_size]
    hbuf = (ctypes.c_uint8 * len(hdr)).from_buffer(hdr)
    r = lib.xex_apply_delta(info, len(info), window_size, ctypes.addressof(hbuf), len(hdr))
    del hbuf
    if r:
        raise ValueError(f"header delta failed ({r})")
    hdr = bytes(hdr[:target_size])
    nsec = struct.unpack_from(">I", hdr, 0x10)[0]
    new_session = _aes(key, hdr[nsec + 0x150: nsec + 0x160], "ecb")
    if _aes(new_session, image_key_source, "ecb") != base_session:
        raise ValueError("patch does not match this base executable")
    patch_key = _aes(new_session, patch_xex[sec + 0x150: sec + 0x160], "ecb")
    data = patch_xex[pe_off:]
    data = data[: len(data) & ~15]
    if enc:
        data = _aes(patch_key, data, "cbc")

    new_size = struct.unpack_from(">I", hdr, nsec + 4)[0]
    img = bytearray(image.ljust(max(len(image), new_size), b"\0"))
    if di_src_off:
        img[di_tgt_off: di_tgt_off + di_src_size] = img[di_src_off: di_src_off + di_src_size]
    end = di_tgt_off + di_src_size
    if end < len(img):
        img[end:] = bytes(len(img) - end)

    buf =(ctypes.c_uint8 * len(img)).from_buffer(img)
    off = 0
    while block_size:
        block = data[off: off + block_size]
        if hashlib.sha1(block).digest() != expected:
            raise ValueError(f"patch block hash mismatch at {off:#x}")
        next_size = struct.unpack_from(">I", block, 0)[0]
        expected = block[4:24]
        body = block[24:]
        r = lib.xex_apply_delta(body, len(body), window_size, ctypes.addressof(buf), len(img))
        if r:
            raise ValueError(f"delta apply failed ({r}) in block at {off:#x}")
        off += block_size
        block_size = next_size
    del buf
    return bytes(img[:new_size])


if __name__ == "__main__":
    import argparse

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("xex")
    ap.add_argument("out")
    ap.add_argument("--patch", help="title update .xexp to apply")
    a = ap.parse_args()
    data = open(a.xex, "rb").read()
    key = RETAIL_KEY
    try:
        img = decode(data)
    except ValueError:
        key = DEVKIT_KEY
        img = decode(data, key)
    if a.patch:
        img = apply_patch(data, img, open(a.patch, "rb").read(), key)
    open(a.out, "wb").write(img)
    print(f"wrote {len(img)} bytes")
