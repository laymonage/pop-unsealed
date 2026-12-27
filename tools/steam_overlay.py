"""Allow the Steam overlay for Prince of Persia in Steam's local copy of its app data, so that the Steam button of a controller opens it.

Usage: python tools/steam_overlay.py show|allow|restore

  show     is the overlay allowed?
  allow    extended/disableoverlay 1 -> 0; set Overlay=1 in unsealed.ini as well, else the controls stop when the overlay closes
  restore  0 -> 1, the file is then byte for byte what it was

Steam has to be closed for allow and restore: it reads the file only when it starts. Only the game's own entry is changed, and only after
every checksum and size of the file was found right; any other format is refused. Steam undoes it when it downloads the entry again.
Setup does the same with its button "Fix Steam overlay..." (tools/setup.py overlay), and tools/steam_overlay_linux.py on Linux. UNSEALED_STEAM_HOME: another Steam folder, for tests.

Format (https://github.com/xPaw/SteamAppInfo, checked with 2300 apps in 256 files): appcache/appinfo/appinfo_XX.vdf, XX from a hash of the
app id (a1 for this game). Header, index, names, data. An entry of the data starts with the SHA-1 of the rest of it. The CRCs in the header
cover the header, index and names, not the data.
"""
import glob
import hashlib
import os
import struct
import subprocess
import sys
import zlib

import games

APP = int(games.STEAM_APP)
MAGIC = 0x0756442A
SETTING = ("appinfo", "extended", "disableoverlay")
HEADER = struct.Struct("<11I")


class Problem(Exception):
    """Something the player can act on; nothing was changed"""


def shard(app):
    h = app ^ app >> 16
    h = h * 0x85EBCA6B & 0xFFFFFFFF
    h ^= h >> 13
    h = h * 0xC2B2AE35 & 0xFFFFFFFF
    return (h ^ h >> 16) & 0xFF


def running():
    """Linux: is Steam running?"""
    if os.environ.get("UNSEALED_STEAM_HOME"):
        return False
    for f in glob.glob("/proc/[0-9]*/comm"):
        try:
            with open(f, encoding="utf-8", errors="replace") as fh:
                if fh.read().strip() == "steam":
                    return True
        except OSError:  # ended since
            pass
    return False


def check_closed():
    if os.environ.get("UNSEALED_STEAM_HOME"):
        return
    if sys.platform == "linux":
        if running():
            raise Problem("Steam is running. Close it with Steam > Exit (closing its window is not enough), then try again.")
        return
    try:
        r = subprocess.run(["tasklist", "/fi", "imagename eq steam.exe", "/fo", "csv", "/nh"], capture_output=True,
                           creationflags=subprocess.CREATE_NO_WINDOW)
    except OSError:
        r = None
    if not r or r.returncode:
        raise Problem("Could not find out whether Steam is running. Nothing was changed.")
    if b'"steam.exe"' in r.stdout.lower():
        raise Problem("Steam is running. Close it with Steam > Exit (closing its window is not enough), then try again.")


class Entry:
    """The game's entry in Steam's file: .allowed, .change (Steam's number of this version of the entry)"""

    def __init__(self, game=None):
        """game: its folder, for a computer with more than one Steam (Linux)"""
        home = os.environ.get("UNSEALED_STEAM_HOME") or games.steam_home(game or games.STEAM)
        if not home:
            raise Problem("Steam was not found.")
        self.path = os.path.normpath(os.path.join(home, games.APPINFO, f"appinfo_{shard(APP):02x}.vdf"))
        try:
            with open(self.path, "rb") as fh:
                self.data = bytearray(fh.read())
        except FileNotFoundError:
            raise Problem(f"{self.path} was not found. Start Steam once, so that it is up to date, and exit it again.")
        try:
            self._parse()
        except (struct.error, IndexError, ValueError, RecursionError):  # ValueError: also a name that is not UTF-8
            raise Problem(f"The format of {self.path} is not known, Steam may have changed it. Nothing was changed.")
        if self.at is None:
            raise Problem("Steam's data for the game no longer has the setting that switches the overlay off. Nothing was changed.")
        value = struct.unpack_from("<I", self.data, self.at)[0]
        if value > 1:
            raise Problem(f"Steam's setting for the overlay has an unknown value ({value}). Nothing was changed.")
        self.allowed = not value

    def _parse(self):
        d = self.data
        magic, _, number, _, apps, index, count, names, size, crc, header_crc = HEADER.unpack_from(d)
        first = HEADER.size + index
        start = first + names
        if (magic != MAGIC or number != shard(APP) or start + size != len(d) or zlib.crc32(d[:HEADER.size - 4]) != header_crc or
                zlib.crc32(d[HEADER.size:start]) != crc):
            raise ValueError
        self.names = [n.decode() for n in bytes(d[first:start]).split(b"\0")[:count]]
        p, found = HEADER.size, None
        for _ in range(apps):
            app, offset, length, rest, change = struct.unpack_from("<5I", d, p)
            if app == APP:
                found = start + offset, start + offset + length, change
            p += 16 + rest
        if p != first:
            raise ValueError
        if not found:
            raise Problem("Steam has no data for Prince of Persia. Is the game in this Steam account's library?")
        self.begin, self.end, self.change = found
        if self.end > len(d) or self._sha1() != d[self.begin:self.begin + 20]:
            raise ValueError
        end, self.at = self._find(self.begin + 20, ())
        if end > self.end:
            raise ValueError

    def _sha1(self):
        return hashlib.sha1(self.data[self.begin + 20:self.end]).digest()

    def _find(self, p, trail):
        """-> (position after this map, position of the value of SETTING or None)"""
        d, hit = self.data, None
        while d[p] != 8:
            kind, name = d[p], trail + (self.names[struct.unpack_from("<I", d, p + 1)[0]].lower(),)
            p += 5
            if kind == 0:
                p, inner = self._find(p, name)
                hit = hit or inner
            elif kind == 1:
                p = d.index(0, p) + 1
            elif kind == 2:
                hit = p if name == SETTING else hit
                p += 4
            elif kind == 7:
                p += 8
            else:
                raise ValueError
        return p + 1, hit

    def set(self, allow):
        check_closed()
        if allow == self.allowed:
            return
        struct.pack_into("<I", self.data, self.at, 0 if allow else 1)
        self.data[self.begin:self.begin + 20] = self._sha1()
        new = self.path + ".unsealed"
        try:
            with open(new, "wb") as fh:
                fh.write(self.data)
            os.replace(new, self.path)
        finally:
            if os.path.exists(new):
                os.remove(new)
        self.allowed = allow


def main():
    if len(sys.argv) != 2 or sys.argv[1] not in ("show", "allow", "restore"):
        sys.exit(__doc__)
    try:
        entry = Entry()
        if sys.argv[1] != "show":
            entry.set(sys.argv[1] == "allow")
    except (Problem, OSError) as e:
        sys.exit(f"error: {e}")
    print("The Steam overlay is", "allowed" if entry.allowed else "switched off by Steam", "for this game:", entry.path)


if __name__ == "__main__":
    main()
