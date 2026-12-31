"""Read PS3 packages (PKG), the format of downloaded content, games and updates.

Usage: python tools/ps3pkg.py PACKAGE                list the files
       python tools/ps3pkg.py PACKAGE OUT_DIR        extract them
Import: p = Package(path); p.content_id; p.files -> {path: Entry}; p.extract(entry, path)

Only packages as the store has them (AES-128 in counter mode with the key that is the same for all of them); the files in them may be protected once more
(.edat), the Epilogue's data are not. The key and the layout have long been public, for example in RPCS3:
  https://github.com/RPCS3/rpcs3/blob/726ef09504caf7c6f39311bfaccc845e7862b69b/rpcs3/Crypto/key_vault.h#L71-L73
  https://github.com/RPCS3/rpcs3/blob/726ef09504caf7c6f39311bfaccc845e7862b69b/rpcs3/Crypto/unpkg.h#L103-L145
Nothing is checked here: setup.py compares the SHA-256 of the files. The AES is Windows' own (advapi32), which Wine has too.
"""
import ctypes
import os
import struct
import sys
from ctypes import wintypes
from dataclasses import dataclass

MAGIC = b"\x7fPKG"
KEY = bytes.fromhex("2e7b71d7c9c9a14ea3221f188828b8f8")
CHUNK = 1 << 20  # 0x10000 blocks: only the last two bytes of the counter change within one
LOW = bytes(n >> 8 for n in range(1 << 16)), bytes(n & 0xFF for n in range(1 << 16))


class PackageError(Exception):
    pass


@dataclass
class Entry:
    path: str
    size: int
    offset: int
    is_dir: bool


class Aes:
    """AES-128, single blocks (ECB), through the Windows CryptoAPI"""
    def __init__(self, key):
        self.api = api = ctypes.WinDLL("advapi32", use_last_error=True)
        handle, dword = ctypes.c_size_t, wintypes.DWORD
        api.CryptAcquireContextW.argtypes = [ctypes.POINTER(handle), wintypes.LPCWSTR, wintypes.LPCWSTR, dword, dword]
        api.CryptImportKey.argtypes = [handle, ctypes.c_char_p, dword, handle, dword, ctypes.POINTER(handle)]
        api.CryptSetKeyParam.argtypes = [handle, dword, ctypes.c_void_p, dword]
        api.CryptEncrypt.argtypes = [handle, handle, wintypes.BOOL, dword, ctypes.c_void_p, ctypes.POINTER(dword), dword]
        provider, self.key = handle(), handle()
        blob = struct.pack("<BBHII", 8, 2, 0, 0x660E, len(key)) + key  # PLAINTEXTKEYBLOB, CALG_AES_128
        self._check(api.CryptAcquireContextW(provider, None, None, 24, 0xF0000000))  # PROV_RSA_AES, CRYPT_VERIFYCONTEXT
        self._check(api.CryptImportKey(provider, blob, len(blob), 0, 0, self.key))
        self._check(api.CryptSetKeyParam(self.key, 4, ctypes.byref(dword(2)), 0))  # KP_MODE, CRYPT_MODE_ECB

    @staticmethod
    def _check(ok):
        if not ok:
            raise PackageError(f"Windows' encryption functions do not work (error {ctypes.get_last_error():#x})")

    def encrypt(self, data: bytearray):
        n = wintypes.DWORD(len(data))
        self._check(self.api.CryptEncrypt(self.key, 0, False, 0, (ctypes.c_char * len(data)).from_buffer(data), n, len(data)))


class Package:
    def __init__(self, path):
        self.f = open(path, "rb")
        h = self.f.read(0x80)
        if len(h) < 0x80 or h[:4] != MAGIC:
            raise PackageError("not a PS3 package")
        revision, kind = struct.unpack_from(">HH", h, 4)
        if (revision, kind) != (0x8000, 1):
            raise PackageError("not a PS3 package as the store has it")
        count, = struct.unpack_from(">I", h, 0x14)
        self.base, self.size = struct.unpack_from(">QQ", h, 0x20)
        self.content_id = h[0x30:0x60].split(b"\0")[0].decode("latin-1")
        self.counter = int.from_bytes(h[0x70:0x80], "big")
        self.aes = Aes(KEY)
        self.files = {}
        table = self._read(0, count * 32)
        for i in range(count):
            name_at, name_size, offset, size, flags, _ = struct.unpack_from(">IIQQII", table, 32 * i)
            name = self._read(name_at, name_size).decode("utf-8", "replace")
            if any(c in name for c in "\\:\0") or ".." in name.split("/") or name.startswith("/"):
                raise PackageError("the package is damaged (file name)")
            self.files[name] = Entry(name, size, offset, flags & 0xFF == 4)

    def _blocks(self, offset, size):
        """The decrypted data in pieces"""
        if offset + size > self.size:
            raise PackageError("the package is damaged (position of a file)")
        end = offset + size
        while offset < end:
            start = offset & ~15
            first = self.counter + start // 16
            stop = min(end, start + CHUNK - (first & 0xFFFF) * 16)  # up to where the third byte of the counter changes
            n = (stop - start + 15) // 16
            stream, low = bytearray((first >> 16 << 16).to_bytes(17, "big")[1:] * n), first & 0xFFFF
            stream[14::16], stream[15::16] = LOW[0][low:low + n], LOW[1][low:low + n]
            self.aes.encrypt(stream)
            self.f.seek(self.base + start)
            data = self.f.read(n * 16)
            if len(data) < stop - start:
                raise PackageError("the package is cut off")
            data = data.ljust(n * 16, b"\0")
            plain = (int.from_bytes(data, "little") ^ int.from_bytes(stream, "little")).to_bytes(n * 16, "little")
            yield plain[offset - start:stop - start]
            offset = stop

    def _read(self, offset, size):
        return b"".join(self._blocks(offset, size))

    def extract(self, entry, path):
        """Write a file; an incomplete one never keeps the final name."""
        tmp = path + ".part"
        try:
            with open(tmp, "wb") as o:
                for d in self._blocks(entry.offset, entry.size):
                    o.write(d)
            os.replace(tmp, path)
        finally:
            if os.path.exists(tmp):
                os.remove(tmp)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    try:
        p = Package(sys.argv[1])
        print(p.content_id)
        for e in p.files.values():
            print("%12s  %s" % ("" if e.is_dir else e.size, e.path))
            if len(sys.argv) == 3:
                path = os.path.join(sys.argv[2], *e.path.split("/"))
                os.makedirs(path if e.is_dir else os.path.dirname(path), exist_ok=True)
                if not e.is_dir:
                    p.extract(e, path)
    except PackageError as e:
        sys.exit("%s: %s" % (sys.argv[1], e))


if __name__ == "__main__":
    main()
