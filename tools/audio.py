"""SoundBao (Ubisoft BAO audio) conversion, Xbox 360 -> PC.

SoundBao body (360 big-endian, PC little-endian):
  u32 object id, u32 class, u32 BAO id, u32 n, n * u32 linked object ids,
  u8, u8 localized, then
    localized == 0: u32 language (0), u32 size, BAO
    localized == 1: u32 count, count * (u32 language, u32 size, BAO); the
                    languages are 1, 2, 3, 5, 8 and 13 (always empty).
Languages map to the StreamedSounds forges: 0 Common, 1 English, 2 French,
3 Spanish, 5 German, 8 Italian.
BAO: 02 1f 00 10 (version; the DLC writes ...11 with the same layout; PC is
...10), u32 0x28 header size, 16-byte GUID, u32 x4 (kind byte at +0x20 =
0x10 event, 0x20 sound header, 0x30 memory resource, 0x50 stream data,
0x70 ...), then the kind's fields, all u32.

Sound headers (kind 0x20), subtype u32 at +0x2c:
  1      one sound: +0x30 data bytes, +0x44 resource BAO id, +0x6c channels,
         +0x74 rate, +0x78 bytes/s, +0x7c/+0x80 samples/bytes (one-shot),
         +0x84/+0x88 samples/bytes (loop), +0x8c codec (1 PCM, 3 Ubi IMA,
         4 Ogg, 5 XMA1), +0x98 kind of sound (0, 7, few 1, 2, 4), +0x9c prefetch bytes, +0xa0.
         Where the data is: +0x50 = 1 a stream file, +0x54 = 1 its start is in the resource, +0x58 = 1 compressed data.
         360 (164 bytes): XMA1; memory sounds add a 32-byte XMAWAVEFORMAT.
         PC (168 bytes): +0xa0 = 1, +0xa4 = -1; memory sounds are PCM s16,
         streamed ones Ogg Vorbis (managed bitrate 72k mono / 112k stereo).
  2-5,7,8  containers (sequence, random, ...): u32 swap, PC inserts a u32 0
         at +0xa4.
  6      multi-layer sound (music: one layer is heard at a time, chosen by the variable at +0x44), +0x48 layers,
         +0x68 bytes/s, +0x6c stream bytes, from +0xa4 (PC: a u32 0 there, layers from +0xa8) per layer 0x28 bytes:
         rate, channels, codec, ?, samples, bytes, ...  The stream file is named after the sound itself: u32 0x00100009, 0,
         layers, blocks, 8 + 4 * layers, size of the first chunk, size of the first block, 16 * u32 layer bytes without
         the first chunk; first chunk = u32 * layers sizes, data (PC 4096 bytes each, 360 none); blocks = u32 3, size
         of the next block (0 = last), u32 * layers sizes, data.  PC: Ogg with pages of 0.3 s, a block for each 480
         samples.  Checked against base sounds that exist on both (0045df4c, 0045df73, 00475696).  Memory variant: copied from the PC game when it has the same sound (0045eeb6).
A sound's data lives in the resource BAO (kind 0x30, its own SoundBao object
with the same localization) and, when streamed, in a StreamedSounds forge
entry "<Language>_BAO_0x<resource id>" (FILEDATA header + one kind-0x50
BAO).  A streamed sound keeps `prefetch` bytes in the resource and the rest
in the stream.  360 XMA data (resource + stream) starts with the
XMAWAVEFORMAT (12 + 20 * streams bytes) and a seek table (u32 ?, u32 packets,
u32 n, u32 0, n u32, u32), then 2048-byte packets.

DLC SoundBaos whose name (BAO id) exists in the PC game differ from their
base 360 copies only in BAO version and GUIDs: the PC object is reused.  The
rest is converted here; XMA is decoded and re-encoded with ffmpeg.

PS3 (notes/ps3.md): the same layout, but codec 7 = ATRAC3 (frames of 1024 samples) or 3 = Ubi IMA (ubi_ima.py), both without a format in
the data, +0x58 = 0 for ATRAC3, and +0x3c is the PC's level already.  Most sounds that the 360 has in memory are streamed there, so
the DLC lacks their resource objects: those that the PC's headers need come from the PC game (link_resources).
"""
from __future__ import annotations

import array
import concurrent.futures as cf
import hashlib
import os
import pickle
import struct
import subprocess
import sys
import threading
import zipfile
from collections import defaultdict

import glob

import datafile
import forge
import objindex
import portdata
import ps3
import ubi_ima

SOUNDBAO = objindex.SOUNDBAO
BAO_SIG = b"\x02\x1f\x00"
PC_VERSION = 0x10
XMA_PACKET = 2048
FFMPEG = os.environ.get("UNSEALED_FFMPEG", "ffmpeg")
OGG_BITRATE = {1: 72000, 2: 112000}
GROUP_SOUNDS, GROUP_BYTES = 50, 32 << 20  # sounds that one start of ffmpeg converts, and how much PCM they may have
ATRAC_FRAME, ATRAC_DELAY = 1024, 1162  # samples; the delay is that of ffmpeg's decoder against the PC's files, the same for all sounds
ATRAC_PADDING = 2048     # the encoder adds at least this many samples in total (up to a frame more, unknown which)
INVERT = bytes(range(255, -1, -1))
PREFETCH_SECONDS = 1.0   # PC prefetch: Ogg header pages + about this much audio


def log(msg):
    print(msg, file=sys.stderr, flush=True)


def swap32(b: bytes) -> bytes:
    a = array.array("I")
    a.frombytes(b[:len(b) & ~3])
    a.byteswap()
    return a.tobytes() + b[len(b) & ~3:]


def be32(b, o):
    return struct.unpack_from(">I", b, o)[0]


def le32(b, o):
    return struct.unpack_from("<I", b, o)[0]


# ---------------------------------------------------------------- SoundBao envelope

LANG_PREFIX = {0: "Common", 1: "English", 2: "French", 3: "Spanish", 5: "German", 8: "Italian"}


def parse(body: bytes, e=">"):
    """-> (head, localized, [(language, bao)]); head = ids + the u8 before the flag."""
    n = struct.unpack_from(e + "I", body, 12)[0]
    p = 16 + 4 * n
    head, loc = body[:p + 1], body[p + 1]
    p += 2
    count = 1
    if loc:
        count = struct.unpack_from(e + "I", body, p)[0]
        p += 4
    entries = []
    for _ in range(count):
        lang, size = struct.unpack_from(e + "II", body, p)
        bao = body[p + 8:p + 8 + size]
        if size and bao[:3] != BAO_SIG:
            raise ValueError(f"SoundBao: no BAO at {p + 8}")
        entries.append((lang, bao))
        p += 8 + size
    if p != len(body) or loc not in (0, 1):
        raise ValueError(f"SoundBao: layout covers {p} of {len(body)} bytes")
    return head, loc, entries


def build_pc(head: bytes, loc: int, entries) -> bytes:
    """PC SoundBao body from the 360 head and PC BAOs."""
    n = be32(head, 12)
    out = bytearray(swap32(head[:16 + 4 * n]) + head[16 + 4 * n:] + bytes([loc]))
    if loc:
        out += struct.pack("<I", len(entries))
    for lang, bao in entries:
        out += struct.pack("<II", lang, len(bao)) + bao
    return bytes(out)


def bao_head_to_pc(h: bytes) -> bytes:
    """40-byte BAO header: version stays as bytes, GUID copied, the rest u32."""
    return h[:3] + bytes([PC_VERSION]) + swap32(h[4:8]) + h[8:24] + swap32(h[24:40])


# New sounds for which the rule below is wrong: BAO id -> dB. Read from the PS3's Epilogue (notes/ps3.md), whose levels are the PC's in
# 4,007 of the 4,015 sounds that it shares with the PC game.
LEVEL_RAISE = {**dict.fromkeys((0x45EEB6, 0x4779AE, 0x477A01, 0x477A04, 0x477A07, 0x477A11, 0x477A25, 0x477A36, 0x477A58, 0x477A68, 0x477A75,
                                0x477A76), 3), 0x47E190: 0}


# Data that the PS3 streams from its main game's files and that the PC game does not have: resource BAO id -> object id that the 360 gives
# it. The three variants of the sound of hu_att_complex_clash_lose (the Hunter loses a clash), about 1 s each. They are silent.
PS3_MAIN_GAME = {0x44146B: 0x1750F263, 0x44146C: 0x1750F264, 0x441472: 0x1750F26A}


def pc_level_raise(h: bytes, lang: int) -> int:
    """dB that the PC version adds to the level (+0x3c, 16.16 dB) of a 360 sound header.

    PC plays a part of its sounds louder than the 360; the headers do not say which.  The rule comes from the 38,784 sounds that both
    versions of the base game have, for the kinds of sound the DLC adds (per language): voice with +0x98 = 0: +3 in 5,620 of 5,678;
    voice with +0x98 = 7 at -7 dB: 52 of 52; other sounds with +0x98 = 0 at -9 dB: 1,155 of 1,165; containers of subtype 4 at -3 dB:
    387 of 388; subtype 5: 171 of 178.  The other groups of new sounds are mostly equal on both, or too mixed to tell: left alone.
    Checked against the PS3's Epilogue: right for 3,389 of 3,402 (per language), the others are in LEVEL_RAISE."""
    if (bao := be32(h, 0x28)) in LEVEL_RAISE:
        return LEVEL_RAISE[bao]
    kind, group, level = be32(h, 0x2C), be32(h, 0x98), struct.unpack_from(">i", h, 0x3C)[0] / 65536
    if kind == 1:
        up = (group == 0 and (lang != 0 or level == -9)) or (group == 7 and lang != 0 and level == -7)
    else:
        up = lang == 0 and (kind == 5 or (kind == 4 and level == -3))
    return 3 if up else 0


def normalized(body: bytes) -> bytes:
    """Body with every embedded BAO's version byte and GUID blanked (for
    matching DLC copies against base-game objects)."""
    b = bytearray(body)
    i = b.find(BAO_SIG)
    while i >= 0:
        if i + 24 <= len(b):
            b[i + 3] = 0
            b[i + 8:i + 24] = bytes(16)
        i = b.find(BAO_SIG, i + 24)
    return bytes(b)


def dlc_changes(body: bytes, bases, pc_entries):
    """Values that the DLC changed in its copy of a main-game event: [(entry, offset, old, new)], the u32 fields where the DLC's event
    differs from the 360 main game's and the PC has the main game's value.  These are the roll-off curve of 12 events (+0x44, -1 in the
    main game) and +0x60 of 0046b308 (meaning unknown).  Events only: sound headers differ in what belongs to the PC's own audio data
    (sample rate, ...).  Used by tools/gen_port_data.py."""
    entries = [b for _, b in parse(body)[2]]
    if len(entries) != len(pc_entries) or any(len(b) < 0x28 or be32(b, 0x20) != 0x10000000 for b in entries):
        return []
    best = None
    for base in bases:
        old = [b for _, b in parse(base)[2]]
        if [len(b) for b in old] != [len(b) for b in entries]:
            continue
        diff = [(i, o) for i, (a, b) in enumerate(zip(old, entries)) for o in range(0x28, len(a) - 3, 4) if a[o:o + 4] != b[o:o + 4]]
        if best is None or len(diff) < len(best[0]):
            best = diff, old
    return [(i, o, be32(best[1][i], o), be32(entries[i], o)) for i, o in (best[0] if best else ())
            if o + 4 <= len(pc_entries[i][1]) and le32(pc_entries[i][1], o) == be32(best[1][i], o)]


def apply_changes(pc_entries, changes):
    out = [(lang, bytearray(b)) for lang, b in pc_entries]
    done = []
    for i, o, was, now in changes:
        if le32(out[i][1], o) == was:
            struct.pack_into("<I", out[i][1], o, now)
            done.append((o, was, now))
    return [(lang, bytes(b)) for lang, b in out], done


def load_variants(rows, want, game_dir: str) -> dict:
    """{object name: {(forge suffix, entry name): body}} of the SoundBaos named in `want`; rows: tools/objindex.py.
    Reads the forges; for the PC game pc_variants does the same faster."""
    todo = defaultdict(list)
    for r in rows:
        if r.get("c") == SOUNDBAO and r["name"] in want:
            todo[r["forge"], r["eid"]].append(r)
    out = defaultdict(dict)
    known = {}  # most entries repeat the same objects: keep each only once (3.4 GB otherwise)
    for fname in sorted({f for f, _ in todo}):
        fg = forge.Forge.open(os.path.join(game_dir, fname))
        key = fname.replace("DataPC", "").replace("Data360", "")
        for ent in fg.entries:
            if (rs := todo.get((fname, ent.id))) is None:
                continue
            df = datafile.DataFile.parse(fg.read(ent))
            objs = dict(df.objects)
            for r in rs:
                obj = objs[r["id"]]
                body = bytes(obj[objindex.envelope(obj, df.endian)[3]:])
                out[r["name"]][key, r["entry"]] = known.setdefault(body, body)
    log(f"sounds: loaded variants of {len(out)} names from {len(todo)} entries")
    return dict(out)


def pc_variants(index_dir: str, tag: str, want) -> dict:
    """load_variants for the PC game, from what tools/objindex.py kept"""
    rows = [r for r in objindex.load(index_dir, "pc", tag) if r.get("c") == SOUNDBAO and r["name"] in want]
    out = defaultdict(dict)
    for r, body in objindex.sound_bodies(index_dir, tag, rows):
        out[r["name"]][r["forge"].replace("DataPC", ""), r["entry"]] = body
    log(f"sounds: loaded variants of {len(out)} names")
    return dict(out)


def stream_forges(game_dir: str):
    for path in sorted(glob.glob(os.path.join(game_dir, "DataPC_StreamedSounds*.forge"))):
        if not objindex.is_ours(path):
            yield forge.Forge.open(path)


# ---------------------------------------------------------------- XMA / ATRAC3 / Ogg

class Atrac:
    """Format of the PS3's codec 7, whose data has none"""
    def __init__(self, ch: int, rate: int, samples: int, loop: bool):
        self.ch, self.rate, self.samples, self.loop = ch, rate, samples, loop

    def riff(self, data: bytes) -> bytes:
        """WAV file for ffmpeg; a loop twice, because only its second round starts with the end of the first"""
        frame = len(data) * ATRAC_FRAME // self.samples
        if self.samples % ATRAC_FRAME or frame * self.samples != len(data) * ATRAC_FRAME or frame % self.ch:
            raise ValueError(f"ATRAC3: {len(data)} bytes for {self.samples} samples")
        fmt = struct.pack("<HHIIHHHHIHHHH", 0x270, self.ch, self.rate, frame * self.rate // ATRAC_FRAME, frame, 0, 14, 1, 4096, 0, 0, 1, 0)
        data *= 2 if self.loop else 1
        return (b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(data)) + b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt
                + b"data" + struct.pack("<I", len(data)) + data)

    def finish(self, pcm: bytes) -> bytes:
        """What ffmpeg decoded -> the sound: without the decoder's delay and the padding, and not upside down"""
        size = 2 * self.ch
        if len(pcm) != self.samples * size * (2 if self.loop else 1):
            raise ValueError(f"ATRAC3: decoded {len(pcm)} bytes, not {self.samples} samples")
        if self.loop:
            pcm = pcm[len(pcm) // 2:]
            pcm = pcm[ATRAC_DELAY * size:] + pcm[:ATRAC_DELAY * size]
        else:
            pcm = pcm[ATRAC_DELAY * size:(self.samples - ATRAC_PADDING + ATRAC_DELAY) * size]
        return pcm.translate(INVERT)  # -x - 1 for each sample


class Codec:
    """ffmpeg wrappers with an on-disk cache keyed by the input bytes.

    prepare() fills the cache with many sounds for each start of ffmpeg, because a start takes long under Wine and Proton (0.1 s). The other
    methods then find them there, and convert one by one what is missing."""

    def __init__(self, cache_dir: str):
        self.cache = cache_dir
        os.makedirs(cache_dir, exist_ok=True)
        self.guard, self.locks = threading.Lock(), {}

    def _path(self, key: bytes, ext: str):
        return os.path.join(self.cache, hashlib.sha1(key).hexdigest() + ext)

    def _cached(self, key: bytes, ext: str, make):
        path = self._path(key, ext)
        with self.guard:
            lock = self.locks.setdefault(path, threading.Lock())
        with lock:  # several sounds share the same data: one thread converts it, the others wait
            if os.path.exists(path):
                with open(path, "rb") as fh:
                    return fh.read()
            data = make()
            with open(path + ".part", "wb") as fh:
                fh.write(data)
            os.replace(path + ".part", path)
            return data

    @staticmethod
    def _ffmpeg(args, data: bytes) -> bytes:
        r = subprocess.run([FFMPEG, "-hide_banner", "-loglevel", "error", "-nostdin", *args],
                           input=data, capture_output=True)
        if r.returncode:
            raise RuntimeError(f"ffmpeg {' '.join(args)}: {r.stderr.decode(errors='replace')[-400:]}")
        return r.stdout

    @staticmethod
    def _riff(xma: bytes, fmt360: bytes | None = None):
        """360 XMA1 data -> (WAV file for ffmpeg, rate, channels).  Streamed data starts with
        the XMAWAVEFORMAT and a seek table (padded so that 2048-byte packets
        follow); memory sounds give the format separately (fmt360) and hold
        only packets."""
        if fmt360 is None:
            fmt360, start = xma, len(xma) % XMA_PACKET
        else:
            start = 0
        nstreams = struct.unpack_from(">H", fmt360, 8)[0]
        flen = 12 + 20 * nstreams
        if fmt360[:2] != b"\x01\x65" or (start and start < flen + 16):
            raise ValueError(f"XMA: no XMAWAVEFORMAT (start {start})")
        f = list(struct.unpack_from(">HHHHHBB", fmt360))
        streams = [struct.unpack_from(">IIIIBBH", fmt360, 12 + 20 * k) for k in range(nstreams)]
        fmt = struct.pack("<HHHHHBB", *f) + b"".join(struct.pack("<IIIIBBH", *s) for s in streams)
        packets = xma[start:]
        rate = streams[0][1]
        ch = sum(s[5] for s in streams)
        riff = (b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(packets)) + b"WAVE"
                + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(packets)) + packets)
        return riff, rate, ch

    @staticmethod
    def _decode_args(ch: int):
        """-> (options of the input, options of the output)"""
        return ["-f", "wav"], ["-f", "s16le", "-ac", str(ch)]

    def to_pcm(self, xma: bytes, fmt360=None):
        """Data of a sound -> (pcm s16le, rate, channels). fmt360: None or the XMAWAVEFORMAT of 360 data, Atrac, or (channels, rate) for Ubi IMA"""
        if isinstance(fmt360, tuple):
            ch, rate = fmt360
            return ubi_ima.decode(xma, ch), rate, ch
        if isinstance(fmt360, Atrac):
            riff, (before, after) = fmt360.riff(xma), self._decode_args(fmt360.ch)
            return (self._cached(riff + b"loop" * fmt360.loop, ".pcm",
                                 lambda: fmt360.finish(self._ffmpeg([*before, "-i", "pipe:0", *after, "pipe:1"], riff))), fmt360.rate, fmt360.ch)
        riff, rate, ch = self._riff(xma, fmt360)
        before, after = self._decode_args(ch)
        return self._cached(riff, ".pcm", lambda: self._ffmpeg([*before, "-i", "pipe:0", *after, "pipe:1"], riff)), rate, ch

    @staticmethod
    def _encode_args(rate: int, ch: int, page_us: int = 0):
        """-> (part of the cache key, options of the input, options of the output)"""
        br = OGG_BITRATE.get(ch, 56000 * ch)
        return (struct.pack("<III", rate, ch, br) + (struct.pack("<I", page_us) if page_us else b""),
                ["-f", "s16le", "-ar", str(rate), "-ac", str(ch)],
                ["-c:a", "libvorbis", "-b:a", str(br), "-minrate", str(br), "-maxrate", str(br),
                 "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact",
                 *(["-page_duration", str(page_us)] if page_us else []), "-f", "ogg"])

    def pcm_to_ogg(self, pcm: bytes, rate: int, ch: int, page_us: int = 0) -> bytes:
        """page_us: longest Ogg page in microseconds (0 = ffmpeg's 1 s)."""
        key, before, after = self._encode_args(rate, ch, page_us)
        return self._cached(pcm + key, ".ogg", lambda: self._ffmpeg([*before, "-i", "pipe:0", *after, "pipe:1"], pcm))

    def _group(self, sounds):
        """One start of ffmpeg for [(input file, output file, options of the input, options of the output)], names in the cache folder. If it
        fails, nothing of the group is kept: then each sound is converted alone and the error is that of the sound."""
        args = [FFMPEG, "-hide_banner", "-loglevel", "error", "-nostdin", "-y"]
        for src, _, before, _ in sounds:
            args += [*before, "-i", src]
        for k, (_, dst, _, after) in enumerate(sounds):
            args += ["-map", f"{k}:a", *after, dst + ".part"]
        r = subprocess.run(args, cwd=self.cache, stdin=subprocess.DEVNULL, capture_output=True)
        parts = [(os.path.join(self.cache, dst + ".part"), os.path.join(self.cache, dst)) for _, dst, _, _ in sounds]
        good = not r.returncode and all(os.path.exists(part) for part, _ in parts)
        if not good:
            log(f"note: ffmpeg failed for a group of {len(sounds)} sounds (code {r.returncode}), they are converted one by one: "
                f"{r.stderr.decode(errors='replace')[-400:]}")
        for part, path in parts:
            if good:
                os.replace(part, path)
            elif os.path.exists(part):
                os.remove(part)

    def _groups(self, ex, sounds, each):
        """sounds: {output file: (size, *what _group wants)}. Sounds of about the same length together, the longest first."""
        groups, size = [], 0
        for n, *sound in sorted(sounds.values(), key=lambda x: (-x[0], x[2])):
            if not groups or len(groups[-1]) == GROUP_SOUNDS or size + n > GROUP_BYTES:
                groups.append([])
                size = 0
            groups[-1].append(sound)
            size += n
        futs = {ex.submit(self._group, g): len(g) for g in groups}
        for f in cf.as_completed(futs):
            f.result()
            each(futs[f])

    def prepare(self, sounds, jobs: int, progress):
        """sounds: [(data, its format as for to_pcm, encode it as well?)]; progress(done, total) counts files."""
        decode, encode, finish = {}, {}, {}
        for xma, fmt, ogg in sounds:
            if isinstance(fmt, tuple):
                continue  # not for ffmpeg
            atrac = isinstance(fmt, Atrac)
            try:
                riff, rate, ch = (fmt.riff(xma), fmt.rate, fmt.ch) if atrac else self._riff(xma, fmt)
            except (ValueError, struct.error):
                continue  # reported when it is converted alone
            pcm = self._path(riff + b"loop" * (atrac and fmt.loop), ".pcm")
            name = os.path.basename(pcm)
            if ogg:
                encode[name, rate, ch] = pcm
            if name not in decode and not os.path.exists(pcm):
                with open(pcm + ".wav", "wb") as fh:
                    fh.write(riff)
                samples = len(riff) * 8  # about: XMA is 8 to 12 times smaller
                decode[name] = (samples, name + ".wav", name + ".raw" if atrac else name, *self._decode_args(ch))
                if atrac:
                    finish[name] = fmt
        done, total = 0, len(decode) + len(encode)

        def each(n):
            nonlocal done
            done += n
            progress(done, total)

        def encoding(item):
            (name, rate, ch), pcm = item
            if not os.path.exists(pcm):
                return None
            with open(pcm, "rb") as fh:
                data = fh.read()
            key, before, after = self._encode_args(rate, ch)
            ogg = self._path(data + key, ".ogg")
            return None if os.path.exists(ogg) else (len(data), name, os.path.basename(ogg), before, after)

        def finishing(item):
            name, fmt = item
            path = os.path.join(self.cache, name)
            if not os.path.exists(path + ".raw"):
                return
            with open(path + ".raw", "rb") as fh:
                raw = fh.read()
            os.remove(path + ".raw")
            try:
                data = fmt.finish(raw)
            except ValueError:
                return  # reported when it is converted alone
            with open(path + ".part", "wb") as fh:
                fh.write(data)
            os.replace(path + ".part", path)

        with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
            self._groups(ex, decode, each)
            list(ex.map(finishing, finish.items()))
            for name in decode:
                os.remove(os.path.join(self.cache, name + ".wav"))
            todo = {x[2]: x for x in ex.map(encoding, encode.items()) if x}
            each(len(encode) - len(todo))
            self._groups(ex, todo, each)


def ogg_info(ogg: bytes):
    """-> (rate, channels, samples) of an Ogg Vorbis file."""
    i = ogg.find(b"\x01vorbis")
    ch, rate = struct.unpack_from("<BI", ogg, i + 11)
    j = ogg.rfind(b"OggS")
    return rate, ch, struct.unpack_from("<q", ogg, j + 6)[0]


def ogg_header_bytes(ogg: bytes) -> int:
    """Length of the leading Ogg pages with granule position 0 (the Vorbis headers)."""
    p = 0
    while ogg[p:p + 4] == b"OggS":
        if struct.unpack_from("<q", ogg, p + 6)[0] != 0:
            break
        ns = ogg[p + 26]
        p += 27 + ns + sum(ogg[p + 27:p + 27 + ns])
    return p


# ---------------------------------------------------------------- layered streams

LAYER_FIRST = 4096      # PC: bytes of each layer in the first chunk
LAYER_PAGE_US = 280000  # the base game's layers have pages of 0.29 s; the player only starts with LAYER_FIRST bytes
LAYER_BLOCK = 480       # samples per block


def split_layers(s: bytes, e: str) -> list[bytes]:
    n, blocks, _, first, size = struct.unpack_from(e + "5I", s, 8)
    layers = [bytearray() for _ in range(n)]

    def take(p):
        q = p + 4 * n
        for k, c in enumerate(struct.unpack_from(e + f"{n}I", s, p)):
            layers[k] += s[q:q + c]
            q += c
        return q

    p = take(0x5C)
    if p != 0x5C + first:
        raise ValueError("layers: first chunk")
    count = 0
    while size:
        tag, after = struct.unpack_from(e + "II", s, p)
        q = take(p + 8)
        if tag != 3 or q != p + size:
            raise ValueError(f"layers: block {count}")
        p, size, count = q, after, count + 1
    if p != len(s) or count != blocks:
        raise ValueError("layers: end")
    return [bytes(x) for x in layers]


def join_layers(layers: list[bytes], samples: int) -> bytes:
    n = len(layers)
    blocks = -(-samples // LAYER_BLOCK)
    rest = [x[LAYER_FIRST:] for x in layers]
    if min(map(len, rest)) < blocks:
        raise ValueError("layers: too short")
    sizes = lambda parts: struct.pack(f"<{n}I", *map(len, parts))
    body = []
    for b in range(blocks):
        parts = [x[len(x) * b // blocks:len(x) * (b + 1) // blocks] for x in rest]
        body.append(sizes(parts) + b"".join(parts))
    head = [x[:LAYER_FIRST] for x in layers]
    out = struct.pack("<7I", 0x00100009, 0, n, blocks, 8 + 4 * n, 4 * n + LAYER_FIRST * n, 8 + len(body[0]))
    out += sizes(rest) + bytes(4 * (16 - n)) + sizes(head) + b"".join(head)
    return out + b"".join(struct.pack("<II", 3, 8 + len(body[b + 1]) if b + 1 < blocks else 0) + x for b, x in enumerate(body))


# ---------------------------------------------------------------- sounds

def is_memory_header(h: bytes) -> bool:
    """360 subtype-1 header with an XMAWAVEFORMAT appended (memory sound)."""
    return len(h) >= 0xA6 and h[0xA4:0xA6] == b"\x01\x65"


class Sounds:
    def __init__(self, conv, index_dir: str, pc_dir: str, cache_dir: str, tables: dict | None, tag: str | None = None):
        """tables: "sounds" of data/tables.json."""
        self.conv = conv
        self.codec = Codec(os.path.join(cache_dir, "audio"))
        self.cache_dir = cache_dir
        self.tag = tag or objindex.pc_tag(pc_dir)
        self.index_dir, self.pc_dir, self.tables = index_dir, pc_dir, tables
        self.bodies = {}            # DLC SoundBao: object id -> (name, body)
        self.by_bao = {}            # BAO id -> object id
        self.streams = {}           # (BAO id, language prefix) -> (forge file, entry name, raw)
        self.override = {}          # object id -> PC body
        self.from_pc = set()        # overrides whose BAOs come from the PC game
        self.pc_original = set()    # overrides that are the whole PC object (already PC ids)
        self.stream_override = {}   # (forge file, entry name) -> raw PC entry
        self.silent = set()         # (BAO id, language prefix) of streams that would need whispers.zip
        self.added = {}             # DLC stream forge file -> [forge.Entry] it gets from the base game
        self.ps3 = conv.ps3 is not None
        self.forges = {}            # name of the 360's forge -> name of the one that is read
        self.missing = {}           # resource BAO id -> PC body, of the sounds that are silent
        self.resources = {}         # object id -> (id, object) of the resource that its sounds need and the files do not have

    # -- input

    def collect(self, dlc_dir: str, names):
        for n in names:
            self.forges[ps3.x360_name(n) if self.ps3 else n] = n
            fg = forge.Forge.open(os.path.join(dlc_dir, n))
            for e in fg.entries:
                raw = fg.read(e)
                if raw[:8] != b"FILEDATA":
                    continue
                if raw[0x1B8:0x1BB] == BAO_SIG:          # stream file "<Language>_BAO_0x<id>"
                    pre, _, rid = e.name.partition("_BAO_0x")
                    self.streams[int(rid, 16), pre] = (n, e.name, raw)
                    continue
                try:
                    df = datafile.DataFile.parse(raw)
                except Exception:
                    continue
                for oid, obj in df.objects:
                    cid, name, flag, bs = objindex.envelope(obj, ">")
                    if cid == SOUNDBAO:
                        body = obj[bs:]
                        if self.ps3:
                            oid, body = self.conv.ps3.get(oid), self._x360_ids(body)
                        self.bodies[oid] = (name, body)
        for oid, (name, _) in self.bodies.items():
            if name.startswith("BAO_0x"):
                self.by_bao[int(name[6:], 16)] = oid
        log(f"sounds: {len(self.bodies)} SoundBao objects, {len(self.streams)} stream files")

    def _x360_ids(self, body: bytes) -> bytes:
        """The object ids at the start of a PS3 body -> the 360's"""
        n = be32(body, 12)
        ids = struct.unpack_from(f">{4 + n}I", body)
        return struct.pack(f">{4 + n}I", self.conv.ps3.get(ids[0]), *ids[1:4], *map(self.conv.ps3.get, ids[4:])) + body[16 + 4 * n:]

    # -- PC originals

    def pc_originals(self):
        want = sorted({name for name, _ in self.bodies.values()})
        key = "2" + hashlib.sha1("\n".join(want).encode()).hexdigest()
        cache = os.path.join(self.cache_dir, f"soundbao_variants_{self.tag}.pkl")
        if os.path.exists(cache):
            with open(cache, "rb") as fh:
                ck, var = pickle.load(fh)
            if ck == key:
                return var
        var = pc_variants(self.index_dir, self.tag, set(want))
        with open(cache, "wb") as fh:
            pickle.dump((key, var), fh)
        return var

    def use_pc_originals(self):
        """DLC SoundBaos whose name exists on PC: the DLC's own shell (ids,
        flags; converted, remapped later) around the PC object's BAOs.  PC
        variants of a name share their BAOs and differ only in the shell."""
        var = self.pc_originals()
        n = whole = 0
        for oid, (name, body) in self.bodies.items():
            v = var.get(name)
            if not v:
                continue
            pc = v[min(v)]
            if len({tuple(parse(b, "<")[2]) for b in v.values()}) > 1:
                self.conv.problem(f"SoundBao {oid:#x} {name}: PC variants differ in their BAOs; took the first")
            head, loc_flag, entries = parse(body)
            _, pc_flag, pc_entries = parse(pc, "<")
            pc_entries, changed = apply_changes(pc_entries, self.tables["changes"].get(str(oid), ()))
            for o, was, now in changed:
                log(f"sounds: {name}: +{o:#x} {was:#x} -> {now:#x} as in the DLC")
            self.conv.stats["soundbao_dlc_values"] += len(changed)
            if (loc_flag, [l for l, _ in entries]) == (pc_flag, [l for l, _ in pc_entries]):
                self.override[oid] = build_pc(head, loc_flag, pc_entries)
            else:
                if changed:
                    self.conv.problem(f"SoundBao {oid:#x} {name}: the DLC's values are lost (another layout)")
                self.override[oid] = pc
                self.pc_original.add(oid)       # PC shell: ids are PC ids already
                whole += 1
            self.from_pc.add(oid)
            n += 1
        self.conv.stats["soundbao_pc_original"] += n
        self.conv.stats["soundbao_pc_original_whole"] += whole
        log(f"sounds: {n} DLC SoundBaos take their BAOs from the PC object ({whole} the whole object)")

    def pc_sound_headers(self):
        """(resource BAO id, language) -> PC subtype-1 header, for every sound
        of the PC game (first object of each name).  Used when a DLC sound
        plays data that only the base game has."""
        cache = os.path.join(self.cache_dir, f"pc_sound_headers_{self.tag}.pkl")
        if os.path.exists(cache):
            with open(cache, "rb") as fh:
                return pickle.load(fh)
        first = {}
        for r in objindex.load(self.index_dir, "pc", self.tag):
            if r.get("c") == SOUNDBAO and r["name"] not in first:
                first[r["name"]] = r
        out = {}
        for _, body in objindex.sound_bodies(self.index_dir, self.tag, first.values()):
            try:
                _, _, entries = parse(body, "<")
            except ValueError:
                continue
            for lang, bao in entries:
                if len(bao) >= 0xA8 and bao[0x23] == 0x20 and le32(bao, 0x2C) == 1:
                    out.setdefault((le32(bao, 0x44), lang), bao)
        log(f"sounds: indexed {len(out)} PC sound headers")
        with open(cache, "wb") as fh:
            pickle.dump(out, fh)
        return out

    def _header_from_pc_stream(self, h: bytes, rid: int, lang: int):
        """Audio fields for a sound whose data is a PC stream file (no prefetch)."""
        hit = self.pc_streams.get((rid, LANG_PREFIX.get(lang)))
        if hit is None:
            return None
        data = hit[0].read(hit[1])[0x1B8 + 40:]
        rate, ch, samples = ogg_info(data)
        out = bytearray(0xA8)
        put = lambda o, v: struct.pack_into("<I", out, o, v)
        put(0x30, len(data))
        put(0x6C, ch)
        put(0x74, rate)
        put(0x78, int(len(data) * rate / samples) if samples else 0)
        if be32(h, 0x84) and not be32(h, 0x7C):
            put(0x84, samples)
            put(0x88, len(data))
        else:
            put(0x7C, samples)
            put(0x80, len(data))
        put(0x8C, 4)
        for o in (0x90, 0x94, 0x98):
            put(o, be32(h, o))
        put(0x50, 1)
        put(0x58, 1)
        put(0xA0, 1)
        put(0xA4, 0xFFFFFFFF)
        self.conv.stats["soundbao_sound_pc_stream"] += 1
        return bytes(out)

    # -- conversion of DLC-only sounds

    def convert_rest(self, jobs: int = 8):
        parsed = {}
        for oid, (name, body) in self.bodies.items():
            if oid in self.override:
                continue
            try:
                parsed[oid] = parse(body)
            except ValueError as ex:
                self.conv.problem(f"SoundBao {oid:#x} {name}: {ex}")
        pc_baos = {}                # (oid, entry index) -> PC BAO
        tasks = []                  # (oid, entry index, language, 360 header)
        for oid, (head, loc, entries) in parsed.items():
            for k, (lang, bao) in enumerate(entries):
                if not bao:
                    pc_baos[oid, k] = b""
                    continue
                kind = bao[0x20]
                if kind in (0x10, 0x70):
                    pc_baos[oid, k] = bao_head_to_pc(bao[:40]) + swap32(bao[40:])
                    self.conv.stats[f"soundbao_bao_{kind:#x}"] += 1
                elif kind == 0x20:
                    st = be32(bao, 0x2C)
                    if st == 1:
                        tasks.append((oid, k, lang, bao))
                    elif st in (2, 3, 4, 5, 7, 8):
                        pc_baos[oid, k] = (bao_head_to_pc(bao[:40]) + swap32(bao[40:0xA4]) + bytes(4)
                                           + swap32(bao[0xA4:]))
                        self.conv.stats[f"soundbao_container_{st}"] += 1
                    elif st == 6 and (be32(bao, 0x28), LANG_PREFIX.get(lang)) in self.streams:
                        pc_baos[oid, k] = self._layers(lang, bao)
                        self.conv.stats["soundbao_layers"] += 1
                    elif st == 6 and (pc := self._layers_from_pc(oid, lang, bao)):
                        pc_baos[oid, k] = pc
                        self.conv.stats["soundbao_layers_pc_copy"] += 1
                    else:
                        self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: sound subtype {st} not converted")
                elif kind != 0x30:          # resources are written with the header that uses them
                    self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: BAO kind {kind:#x} not handled")
        self.pc_headers = self.pc_sound_headers()
        self.pc_streams = {}
        for fg in stream_forges(self.pc_dir):
            for e in fg.entries:
                pre, _, r = e.name.partition("_BAO_0x")
                if r:
                    self.pc_streams[int(r, 16), pre] = (fg, e)
        self._base_streams()
        log(f"sounds: converting {len(tasks)} XMA sounds with {jobs} jobs ...")
        self._prepare(parsed, tasks, jobs)
        with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = {ex.submit(self._sound, parsed, lang, bao): (oid, k) for oid, k, lang, bao in tasks}
            for f in cf.as_completed(futs):
                oid, k = futs[f]
                try:
                    hdr, resource, stream = f.result()
                except Exception as e:
                    self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]} entry {k}: {e!r}")
                    continue
                pc_baos[oid, k] = hdr
                self.conv.stats["soundbao_sound"] += 1
                if resource:
                    roid, rk, rbao = resource
                    pc_baos[roid, rk] = rbao
                if stream:
                    self.stream_override[stream[0]] = stream[1]
        for (oid, k), pc in pc_baos.items():
            lang, bao = parsed[oid][2][k]
            if bao and bao[0x20] == 0x20 and not self.ps3 and (up := pc_level_raise(bao, lang)):
                pc_baos[oid, k] = pc[:0x3C] + struct.pack("<i", struct.unpack_from("<i", pc, 0x3C)[0] + (up << 16)) + pc[0x40:]
                self.conv.stats["soundbao_level_raised"] += 1
        # assemble every object whose BAOs were all converted
        for oid, (head, loc, entries) in parsed.items():
            if all((oid, k) in pc_baos for k in range(len(entries))):
                self.override[oid] = build_pc(head, loc, [(lang, pc_baos[oid, k])
                                                          for k, (lang, _) in enumerate(entries)])
            else:
                miss = [k for k in range(len(entries)) if (oid, k) not in pc_baos]
                self.conv.stats["soundbao_unconverted"] += 1
                kinds = {entries[k][1][0x20] for k in miss}
                if kinds == {0x30}:
                    self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: resource entries {miss} not used by any converted sound")

        if self.ps3:
            self.link_resources()

    def link_resources(self):
        """Sounds whose PC header has data in memory, but whose object does not name the resource: the PS3 streams them. They get the
        PC game's resource object (Converter.entry adds it before the sound).  In the 360's files 161 sounds of WorldSection01 are
        like that too (notes/world.md); they are left as they are."""
        need = {}
        for oid, body in self.override.items():
            head, _, entries = parse(body, "<")
            for _, h in entries:
                if h and h[0x23] == 0x20 and le32(h, 0x2C) == 1 and (le32(h, 0x9C) or not le32(h, 0x50)):
                    if le32(head, 12) == 0:
                        need[oid] = le32(h, 0x44)
        if not need:
            return
        names = {f"BAO_0x{rid:08x}" for rid in need.values()}
        found = {}
        rows = [r for r in objindex.load(self.index_dir, "pc", self.tag) if r.get("c") == SOUNDBAO and r["name"] in names]
        bodies = [(r["name"], body) for r, body in objindex.sound_bodies(self.index_dir, self.tag, rows)]
        for full, body in bodies + [(f"BAO_0x{rid:08x}", body) for rid, body in self.missing.items()]:
            name = full.encode()
            found.setdefault(full, (le32(body, 0), struct.pack("<III", SOUNDBAO, len(body), len(name)) + name + b"\0" + body))
        for oid, rid in need.items():
            if (res := found.get(f"BAO_0x{rid:08x}")) is None:
                self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: resource {rid:#x} is neither in the DLC nor in the PC game")
            else:
                self.resources[oid] = res
        self.conv.stats["soundbao_resource_added"] = len(self.resources)

    def _base_streams(self):
        """Stream files that neither the DLC nor the PC game has, only the 360 main game: taken from whispers.zip (tools/whispers.py),
        into the DLC's forge of the same language.  Without that file the sound is silence of the same length."""
        pack = {}
        if os.path.exists(portdata.WHISPERS):
            with zipfile.ZipFile(portdata.WHISPERS) as z:
                pack = {n: z.read(n) for n in z.namelist()}
        for t in self.tables["streams"]:
            pre, _, rid = t["name"].partition("_BAO_0x")
            raw = pack.get(t["name"])
            if raw is None:
                raw = bytes.fromhex(t["head"])
                self.silent.add((int(rid, 16), pre))
            self.conv.stats["stream_files_silent" if (int(rid, 16), pre) in self.silent else "stream_files_from_base"] += 1
            fname = self.forges.get(t["forge"], t["forge"])
            self.streams[int(rid, 16), pre] = (fname, t["name"], raw)
            self.added.setdefault(fname, []).append(forge.Entry(
                0, t["id"], 0, t["name"], t["hash"], bytes.fromhex(t["unk16"]), 0, 0, t["c"], t["timestamp"], bytes.fromhex(t["tail"])))

    def _layers_from_pc(self, oid: int, lang, h: bytes) -> bytes | None:
        """Multi-layer memory sound (data inside the header BAO) that copies a main-game sound under another id: the PC BAO of that
        sound, with the DLC's ids and its +0x3c."""
        name = self.tables["layers"].get(str(oid))
        found = pc_variants(self.index_dir, self.tag, {name}) if name else {}
        for _, body in sorted(found.get(name, {}).items()):
            for l, pc in parse(body, "<")[2]:
                if l == lang and pc and pc[0x23] == 0x20 and le32(pc, 0x2C) == 6:
                    return bao_head_to_pc(h[:40]) + pc[40:0x3C] + swap32(h[0x3C:0x40]) + pc[0x40:]
        return None

    def _layers(self, lang, h: bytes) -> bytes:
        """360 multi-layer header -> PC header; its stream goes to stream_override."""
        fname, ename, raw = self.streams[be32(h, 0x28), LANG_PREFIX[lang]]
        n = be32(h, 0x48)
        out = bytearray(bao_head_to_pc(h[:40]) + swap32(h[40:0xA4]) + bytes(4) + swap32(h[0xA4:]))
        put = lambda o, v: struct.pack_into("<I", out, o, v)
        xma = split_layers(raw[0x1B8 + 40:], ">")
        samples = {be32(h, 0xB4 + 0x28 * k) for k in range(n)}
        if len(xma) != n or len(samples) != 1:
            raise ValueError("layers differ in length")
        samples = samples.pop()

        def encode(k):
            pcm, rate, ch = self.codec.to_pcm(xma[k], self._format(h, 0xA4 + 0x28 * k))
            if len(pcm) != samples * 2 * ch or (rate, ch) != (be32(h, 0xA4 + 0x28 * k), be32(h, 0xA8 + 0x28 * k)):
                raise ValueError(f"layer {k}: {len(pcm)} bytes, {rate} Hz, {ch} channels")
            return self.codec.pcm_to_ogg(pcm, rate, ch, LAYER_PAGE_US)

        with cf.ThreadPoolExecutor(max_workers=n) as ex:
            ogg = list(ex.map(encode, range(n)))
        for k, o in enumerate(ogg):
            if ogg_info(o)[2] != samples:
                raise ValueError(f"layer {k}: {ogg_info(o)[2]} samples, not {samples}")
            put(0xB0 + 0x28 * k, 4)
            put(0xBC + 0x28 * k, len(o))
        data = join_layers(ogg, samples)
        put(0x68, sum(len(o) - LAYER_FIRST for o in ogg) * be32(h, 0xA4) // samples)
        put(0x6C, len(data))
        sb = bao_head_to_pc(raw[0x1B8:0x1B8 + 40]) + data
        hdr = bytearray(raw[:0x1B8])
        struct.pack_into("<I", hdr, 0x18B, len(sb))
        self.stream_override[fname, ename] = bytes(hdr) + sb
        return bytes(out)

    def _silence(self, h: bytes, rid: int) -> bytes:
        """Header for a sound of PS3_MAIN_GAME: PCM in memory; link_resources makes the resource from self.missing"""
        ch, samples = be32(h, 0x6C), be32(h, 0x7C)
        size = 2 * ch * samples
        out = bytearray(bao_head_to_pc(h[:40]) + swap32(h[40:0xA0]) + struct.pack("<II", 1, 0xFFFFFFFF))
        for o, v in ((0x30, size), (0x50, 0), (0x54, 0), (0x58, 0), (0x78, 2 * ch * be32(h, 0x74)), (0x80, size), (0x8C, 1), (0x9C, 0)):
            struct.pack_into("<I", out, o, v)
        bao = bao_head_to_pc(h[:0x20] + struct.pack(">II", 0x30000000, 0)) + bytes(size)
        self.missing[rid] = struct.pack("<IIIIBBII", PS3_MAIN_GAME[rid], SOUNDBAO, rid, 0, 0, 0, 0, len(bao)) + bao
        self.conv.stats["soundbao_sound_silent"] += 1
        return bytes(out)

    def _uses_base_data(self, rid: int, lang: int) -> bool:
        """The DLC does not have the data of this sound, only the base game has"""
        roid = self.by_bao.get(rid)
        return (roid is None or roid in self.from_pc) and (rid, LANG_PREFIX.get(lang)) not in self.streams

    @staticmethod
    def _format(h: bytes, o: int):
        """The format of a layer (its fields are at o), None if it is in the data"""
        rate, ch, codec = struct.unpack_from(">3I", h, o)
        return (ch, rate) if codec == 3 else None

    def _xma(self, parsed, lang, h: bytes):
        """-> (entry in the resource object, resource BAO, XMA data, its format if the data does not have it) of a sound header"""
        rid, pf, memory = be32(h, 0x44), be32(h, 0x9C), self._memory(h)
        roid, stream = self.by_bao.get(rid), self.streams.get((rid, LANG_PREFIX.get(lang)))
        res = rk = None
        if roid is not None:
            if roid not in parsed:
                raise ValueError(f"resource {rid:#x} not parsed")
            rhead, rloc, rentries = parsed[roid]
            rk = next((i for i, (l, b) in enumerate(rentries) if l == lang and b), None)
            if rk is None:
                raise ValueError(f"resource {rid:#x} has no language {lang}")
            res = rentries[rk][1]
        if memory:
            if res is None:
                raise ValueError(f"memory sound without resource {rid:#x}")
            xma = res[40:]
            # usually bare packets; some resources carry their own format + seek table
            fmt = None if xma[:2] == b"\x01\x65" or self.ps3 else h[0xA4:0xC4]
        else:
            head = res[40:40 + pf] if (pf and res is not None) else b""
            tail = stream[2][0x1B8 + 40:] if stream else b""
            xma = head + tail
            fmt = None
        if self.ps3 and xma[:2] != b"\x01\x65":  # the two streams of _base_streams are the 360's
            codec, ch, rate = be32(h, 0x8C), be32(h, 0x6C), be32(h, 0x74)
            if codec == 7:
                fmt = Atrac(ch, rate, be32(h, 0x7C) or be32(h, 0x84), not be32(h, 0x7C))
            elif codec == 3:
                fmt = ch, rate
            else:
                raise ValueError(f"codec {codec} not converted")
        return rk, res, xma, fmt

    def _memory(self, h: bytes) -> bool:
        """The sound's data is in its resource"""
        return be32(h, 0x50) == 0 if self.ps3 else is_memory_header(h)

    def _prepare(self, parsed, tasks, jobs: int):
        """The sounds of all tasks into the codec's cache. What cannot be read is left out: _sound says why."""
        sounds = []
        for _, _, lang, h in tasks:
            rid = be32(h, 0x44)
            if (be32(h, 0x8C) != 5 and not self.ps3) or self._uses_base_data(rid, lang) or (rid, LANG_PREFIX.get(lang)) in self.silent:
                continue
            try:
                _, _, xma, fmt = self._xma(parsed, lang, h)
            except ValueError:
                continue
            if self._memory(h) or len(xma) == be32(h, 0x30):
                sounds.append((xma, fmt, not self._memory(h)))
        self.codec.prepare(sounds, jobs, lambda done, total: log(f"  {len(tasks) * done // max(total, 1)}/{len(tasks)}"))

    def _sound(self, parsed, lang, h: bytes):
        """One 360 subtype-1 header -> (PC header, (resource oid, entry, PC BAO) or None, stream or None)."""
        g = lambda o: be32(h, o)
        size, rid, codec, pf = g(0x30), g(0x44), g(0x8C), g(0x9C)
        if codec != 5 and not self.ps3:
            raise ValueError(f"codec {codec} (only XMA converted)")
        memory = self._memory(h)
        roid = self.by_bao.get(rid)
        stream = self.streams.get((rid, LANG_PREFIX.get(lang)))
        if self._uses_base_data(rid, lang):
            pc = self.pc_headers.get((rid, lang))
            if pc is None:
                pc = self._header_from_pc_stream(h, rid, lang)
            if pc is None and self.ps3 and rid in PS3_MAIN_GAME:
                return self._silence(h, rid), None, None
            if pc is None:
                raise ValueError(f"data {rid:#x} is neither in the DLC nor in the PC game")
            # the data is the base game's: take the PC header's audio fields
            out = bytearray(bao_head_to_pc(h[:40]) + swap32(h[40:0xA0]) + pc[0xA0:])
            out[0x30:0x34] = pc[0x30:0x34]
            if self.ps3:
                out[0x50:0x5C] = pc[0x50:0x5C]  # the PC may have in memory what the PS3 streams
            out[0x6C:0x90] = pc[0x6C:0x90]
            out[0x9C:0xA0] = pc[0x9C:0xA0]      # +0x90 to +0x98 belong to the sound: +0x98 is the same on both platforms in all 36,902 pairs
            self.conv.stats["soundbao_sound_base_data"] += 1
            return bytes(out), None, None
        rk, res, xma, fmt = self._xma(parsed, lang, h)
        if (rid, LANG_PREFIX.get(lang)) in self.silent:
            rate, ch = g(0x74), g(0x6C)
            pcm = bytes(2 * ch * g(0x7C))
        else:
            if len(xma) != size and not memory and not (self.ps3 and xma[:2] == b"\x01\x65"):
                raise ValueError(f"XMA data {len(xma)} bytes, header says {size}")
            pcm, rate, ch = self.codec.to_pcm(xma, fmt)
        samples = len(pcm) // (2 * ch)
        if memory:
            data, pc_codec, pc_pf = pcm, 1, 0
        else:
            data, pc_codec = self.codec.pcm_to_ogg(pcm, rate, ch), 4
            samples = ogg_info(data)[2]        # final granule: what the decoder yields
            if pf == 0:
                pc_pf = 0
            elif pf >= size:
                pc_pf = len(data)                  # everything in memory, as on 360
            else:
                hb = ogg_header_bytes(data)
                pc_pf = min(len(data), hb + int((len(data) - hb) * rate * PREFETCH_SECONDS / max(samples, 1)))
        out = bytearray(bao_head_to_pc(h[:40]) + swap32(h[40:0xA0]) + struct.pack("<II", 1, 0xFFFFFFFF))
        put = lambda o, v: struct.pack_into("<I", out, o, v)
        put(0x30, len(data))
        put(0x78, int(len(data) * rate / samples) if samples else 0)
        if g(0x84) and not g(0x7C):           # loop only
            put(0x84, samples)
            put(0x88, len(data))
        elif g(0x84):
            raise ValueError("intro + loop sounds not supported")
        else:
            put(0x7C, samples)
            put(0x80, len(data))
            put(0x88, 0)
        put(0x8C, pc_codec)
        put(0x9C, pc_pf)
        if self.ps3:
            put(0x54, int(0 < pc_pf < len(data)))
            put(0x58, 0 if memory else 1)
        resource = None
        if memory or pc_pf:
            if res is None:
                raise ValueError(f"no resource object for BAO {rid:#x}")
            resource = (roid, rk, bao_head_to_pc(res[:40]) + (data if memory else data[:pc_pf]))
        st = None
        if not memory and pc_pf < len(data):
            if stream is None:
                raise ValueError(f"no {LANG_PREFIX.get(lang)} stream file for BAO {rid:#x}")
            fname, ename, raw = stream
            sb = bao_head_to_pc(raw[0x1B8:0x1B8 + 40]) + data[pc_pf:]
            hdr = bytearray(raw[:0x1B8])
            struct.pack_into("<I", hdr, 0x18B, len(sb))
            st = ((fname, ename), bytes(hdr) + sb)
        return bytes(out), resource, st
