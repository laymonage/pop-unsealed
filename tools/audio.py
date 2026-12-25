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
         4 Ogg, 5 XMA1), +0x9c prefetch bytes, +0xa0.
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
from collections import defaultdict

import glob

import datafile
import forge
import objindex

SOUNDBAO = 0xD8295DCB
BAO_SIG = b"\x02\x1f\x00"
PC_VERSION = 0x10
XMA_PACKET = 2048
OGG_BITRATE = {1: 72000, 2: 112000}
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


def pc_level_raise(h: bytes, lang: int) -> int:
    """dB that the PC version adds to the level (+0x3c, 16.16 dB) of a 360 sound header.

    PC plays a part of its sounds louder than the 360; the headers do not say which.  The rule comes from the 38,784 sounds that both
    versions of the base game have, for the kinds of sound the DLC adds (per language): voice with +0x98 = 0: +3 in 5,620 of 5,678;
    voice with +0x98 = 7 at -7 dB: 52 of 52; other sounds with +0x98 = 0 at -9 dB: 1,155 of 1,165; containers of subtype 4 at -3 dB:
    387 of 388; subtype 5: 171 of 178.  The other groups of new sounds are mostly equal on both, or too mixed to tell: left alone."""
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


def keep_dlc_values(body: bytes, bases, pc_entries):
    """The PC game's event BAOs with the values that the DLC changed: u32 fields where the DLC's event differs from the 360 base game's and the
    PC has that base value.  -> (entries, [(offset, old, new)]).  These are the roll-off curve of 12 events (+0x44, -1 in the base game) and
    +0x60 of 0046b308 (meaning unknown).  Events only: sound headers differ in what belongs to the PC's own audio data (sample rate, ...)."""
    entries = [b for _, b in parse(body)[2]]
    if len(entries) != len(pc_entries) or any(len(b) < 0x28 or be32(b, 0x20) != 0x10000000 for b in entries):
        return pc_entries, []
    best = None
    for base in bases:
        old = [b for _, b in parse(base)[2]]
        if [len(b) for b in old] != [len(b) for b in entries]:
            continue
        diff = [(i, o) for i, (a, b) in enumerate(zip(old, entries)) for o in range(0x28, len(a) - 3, 4) if a[o:o + 4] != b[o:o + 4]]
        if best is None or len(diff) < len(best[0]):
            best = diff, old
    out = [(lang, bytearray(b)) for lang, b in pc_entries]
    done = []
    for i, o in best[0] if best else ():
        was, now, b = be32(best[1][i], o), be32(entries[i], o), out[i][1]
        if o + 4 <= len(b) and le32(b, o) == was:
            struct.pack_into("<I", b, o, now)
            done.append((o, was, now))
    return [(lang, bytes(b)) for lang, b in out], done


# ---------------------------------------------------------------- XMA / Ogg

class Codec:
    """ffmpeg wrappers with an on-disk cache keyed by the input bytes."""

    def __init__(self, cache_dir: str):
        self.cache = cache_dir
        os.makedirs(cache_dir, exist_ok=True)

    def _cached(self, key: bytes, ext: str, make):
        path = os.path.join(self.cache, hashlib.sha1(key).hexdigest() + ext)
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
        r = subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-nostdin", *args],
                           input=data, capture_output=True)
        if r.returncode:
            raise RuntimeError(f"ffmpeg {' '.join(args)}: {r.stderr.decode(errors='replace')[-400:]}")
        return r.stdout

    def xma_to_pcm(self, xma: bytes, fmt360: bytes | None = None):
        """360 XMA1 data -> (pcm s16le, rate, channels).  Streamed data starts with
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
        pcm = self._cached(riff, ".pcm", lambda: self._ffmpeg(
            ["-f", "wav", "-i", "pipe:0", "-f", "s16le", "-ac", str(ch), "pipe:1"], riff))
        return pcm, rate, ch

    def pcm_to_ogg(self, pcm: bytes, rate: int, ch: int, page_us: int = 0) -> bytes:
        """page_us: longest Ogg page in microseconds (0 = ffmpeg's 1 s)."""
        br = OGG_BITRATE.get(ch, 56000 * ch)
        key = pcm + struct.pack("<III", rate, ch, br) + (struct.pack("<I", page_us) if page_us else b"")
        return self._cached(key, ".ogg", lambda: self._ffmpeg(
            ["-f", "s16le", "-ar", str(rate), "-ac", str(ch), "-i", "pipe:0",
             "-c:a", "libvorbis", "-b:a", str(br), "-minrate", str(br), "-maxrate", str(br),
             "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:a", "+bitexact",
             *(["-page_duration", str(page_us)] if page_us else []), "-f", "ogg", "pipe:1"], pcm))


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
    def __init__(self, conv, root: str, index_dir: str, pc_dir: str, x360_dir: str, cache_dir: str, tag: str | None = None):
        self.conv = conv
        self.codec = Codec(os.path.join(cache_dir, "audio"))
        self.cache_dir = cache_dir
        self.tag = tag or objindex.pc_tag(pc_dir)
        self.index_dir, self.pc_dir, self.x360_dir = index_dir, pc_dir, x360_dir
        self.bodies = {}            # DLC SoundBao: object id -> (name, body)
        self.by_bao = {}            # BAO id -> object id
        self.streams = {}           # (BAO id, language prefix) -> (forge file, entry name, raw)
        self.override = {}          # object id -> PC body
        self.from_pc = set()        # overrides whose BAOs come from the PC game
        self.pc_original = set()    # overrides that are the whole PC object (already PC ids)
        self.stream_override = {}   # (forge file, entry name) -> raw PC entry
        self.added = {}             # DLC stream forge file -> [forge.Entry] it gets from the base game

    # -- input

    def collect(self, dlc_dir: str, names):
        for n in names:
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
                        self.bodies[oid] = (name, obj[bs:])
        for oid, (name, _) in self.bodies.items():
            if name.startswith("BAO_0x"):
                self.by_bao[int(name[6:], 16)] = oid
        log(f"sounds: {len(self.bodies)} SoundBao objects, {len(self.streams)} stream files")

    # -- PC originals

    def pc_originals(self):
        want = sorted({name for name, _ in self.bodies.values()})
        key = hashlib.sha1("\n".join(want).encode()).hexdigest()
        cache = os.path.join(self.cache_dir, f"soundbao_variants_{self.tag}.pkl")
        if os.path.exists(cache):
            with open(cache, "rb") as fh:
                ck, var = pickle.load(fh)
            if ck == key:
                return var
        var = self._load_variants(set(want))
        with open(cache, "wb") as fh:
            pickle.dump((key, var), fh)
        return var

    def _load_variants(self, want):
        """{name: {"pc": {(forge, entry): body}, "base": {(forge, entry): normalized body}}}"""
        rows = defaultdict(list)
        for side in ("pc", "base"):
            for r in objindex.load(self.index_dir, side, self.tag):
                if r.get("c") == SOUNDBAO and r["name"] in want:
                    rows[side, r["forge"], r["eid"]].append(r)
        var = defaultdict(lambda: {"pc": {}, "base": {}})
        for (side, fname, eid), rs in rows.items():
            d = self.pc_dir if side == "pc" else self.x360_dir
            fg = forge.Forge.open(os.path.join(d, fname))
            ent = next(e for e in fg.entries if e.id == eid)
            objs = dict(datafile.DataFile.parse(fg.read(ent)).objects)
            key = fname.replace("DataPC", "").replace("Data360", "")
            for r in rs:
                obj = objs[r["id"]]
                bs = objindex.envelope(obj, "<" if side == "pc" else ">")[3]
                body = obj[bs:]
                var[r["name"]][side][key, r["entry"]] = body if side == "pc" else normalized(body)
        log(f"sounds: loaded variants of {len(var)} names from {len(rows)} entries")
        return dict(var)

    def use_pc_originals(self):
        """DLC SoundBaos whose name exists on PC: the DLC's own shell (ids,
        flags; converted, remapped later) around the PC object's BAOs.  PC
        variants of a name share their BAOs and differ only in the shell."""
        var = self.pc_originals()
        n = whole = 0
        for oid, (name, body) in self.bodies.items():
            v = var.get(name)
            if not v or not v["pc"]:
                continue
            nb = normalized(body)
            loc = [k for k, b in v["base"].items() if b == nb and k in v["pc"]]
            pc = v["pc"][loc[0]] if loc else next(iter(v["pc"].values()))
            if len({parse(b, "<")[2] and tuple(parse(b, "<")[2]) for b in v["pc"].values()}) > 1 and not loc:
                self.conv.problem(f"SoundBao {oid:#x} {name}: PC variants differ in their BAOs; took the first")
            head, loc_flag, entries = parse(body)
            _, pc_flag, pc_entries = parse(pc, "<")
            pc_entries, changed = keep_dlc_values(nb, v["base"].values(), pc_entries)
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
        rows = defaultdict(set)
        for r in first.values():
            rows[r["forge"], r["eid"]].add(r["id"])
        out = {}
        for (fname, eid), ids in rows.items():
            fg = forge.Forge.open(os.path.join(self.pc_dir, fname))
            ent = next(e for e in fg.entries if e.id == eid)
            for oid, obj in datafile.DataFile.parse(fg.read(ent)).objects:
                if oid not in ids:
                    continue
                try:
                    _, _, entries = parse(obj[objindex.envelope(obj, "<")[3]:], "<")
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
                    elif st == 6 and (pc := self._layers_from_base(lang, bao)):
                        pc_baos[oid, k] = pc
                        self.conv.stats["soundbao_layers_pc_copy"] += 1
                    else:
                        self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: sound subtype {st} not converted")
                elif kind != 0x30:          # resources are written with the header that uses them
                    self.conv.problem(f"SoundBao {oid:#x} {self.bodies[oid][0]}: BAO kind {kind:#x} not handled")
        self.pc_headers = self.pc_sound_headers()
        self.pc_streams = {}
        for path in sorted(glob.glob(os.path.join(self.pc_dir, "DataPC_StreamedSounds*.forge"))):
            if path.endswith("_dlc.forge"):     # the mod is installed there
                continue
            fg = forge.Forge.open(path)
            for e in fg.entries:
                pre, _, r = e.name.partition("_BAO_0x")
                if r:
                    self.pc_streams[int(r, 16), pre] = (fg, e)
        self._base_streams(tasks)
        log(f"sounds: converting {len(tasks)} XMA sounds with {jobs} jobs ...")
        done = 0
        with cf.ThreadPoolExecutor(max_workers=jobs) as ex:
            futs = {ex.submit(self._sound, parsed, lang, bao): (oid, k) for oid, k, lang, bao in tasks}
            for f in cf.as_completed(futs):
                oid, k = futs[f]
                done += 1
                if done % 250 == 0:
                    log(f"  {done}/{len(tasks)}")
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
            if bao and bao[0x20] == 0x20 and (up := pc_level_raise(bao, lang)):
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

    def _base_streams(self, tasks):
        """Stream files that neither the DLC nor the PC game has, only the 360
        game: taken from there, into the DLC's forge of the same language."""
        dlc_forge = {pre: fname for (_, pre), (fname, _, _) in self.streams.items()}
        want = defaultdict(set)
        for _, _, lang, h in tasks:
            rid, pre = be32(h, 0x44), LANG_PREFIX.get(lang)
            if not (rid in self.by_bao or (rid, pre) in self.streams or (rid, pre) in self.pc_streams
                    or (rid, lang) in self.pc_headers) and pre in dlc_forge:
                want[pre].add(rid)
        for pre, rids in want.items():
            fname = dlc_forge[pre]
            fg = forge.Forge.open(os.path.join(self.x360_dir, fname.replace("_dlc.forge", ".forge")))
            for e in fg.entries:
                p, _, r = e.name.partition("_BAO_0x")
                if p == pre and r and int(r, 16) in rids:
                    self.streams[int(r, 16), pre] = (fname, e.name, fg.read(e))
                    self.added.setdefault(fname, []).append(e)
                    self.conv.stats["stream_files_from_base"] += 1

    def _layers_from_base(self, lang, h: bytes) -> bytes | None:
        """Multi-layer memory sound (data inside the header BAO) that copies a
        base game sound under another id: the PC BAO of that sound, with the
        DLC's ids and its +0x3c.  None if the base game has no such sound."""
        same = lambda b: (b[0x2C:0x3C], b[0x40:])      # all but version, GUID, id and +0x3c

        def baos(side, d, e, want):
            entries = defaultdict(dict)
            for r in objindex.load(self.index_dir, side, self.tag):
                if r.get("c") == SOUNDBAO and want(r):
                    entries[r["forge"], r["eid"]][r["id"]] = r["name"]
            for (fname, eid), ids in entries.items():
                fg = forge.Forge.open(os.path.join(d, fname))
                ent = next(x for x in fg.entries if x.id == eid)
                for oid, obj in datafile.DataFile.parse(fg.read(ent)).objects:
                    if oid in ids:
                        for l, b in parse(obj[objindex.envelope(obj, e)[3]:], e)[2]:
                            if l == lang and b:
                                yield ids[oid], b

        for name, b in baos("base", self.x360_dir, ">", lambda r: len(h) <= r["n"] < len(h) + 200):
            if len(b) != len(h) or same(b) != same(h):
                continue
            for _, pc in baos("pc", self.pc_dir, "<", lambda r: r["name"] == name):
                if pc[0x23] == 0x20 and le32(pc, 0x2C) == 6:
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
            pcm, rate, ch = self.codec.xma_to_pcm(xma[k])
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

    def _sound(self, parsed, lang, h: bytes):
        """One 360 subtype-1 header -> (PC header, (resource oid, entry, PC BAO) or None, stream or None)."""
        g = lambda o: be32(h, o)
        size, rid, codec, pf = g(0x30), g(0x44), g(0x8C), g(0x9C)
        if codec != 5:
            raise ValueError(f"codec {codec} (only XMA converted)")
        memory = is_memory_header(h)
        roid = self.by_bao.get(rid)
        stream = self.streams.get((rid, LANG_PREFIX.get(lang)))
        if (roid is None or roid in self.from_pc) and stream is None:
            pc = self.pc_headers.get((rid, lang))
            if pc is None:
                pc = self._header_from_pc_stream(h, rid, lang)
            if pc is None:
                raise ValueError(f"data {rid:#x} is neither in the DLC nor in the PC game")
            # the data is the base game's: take the PC header's audio fields
            out = bytearray(bao_head_to_pc(h[:40]) + swap32(h[40:0xA0]) + pc[0xA0:])
            out[0x30:0x34] = pc[0x30:0x34]
            out[0x6C:0xA0] = pc[0x6C:0xA0]
            self.conv.stats["soundbao_sound_base_data"] += 1
            return bytes(out), None, None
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
            fmt = None if xma[:2] == b"\x01\x65" else h[0xA4:0xC4]
        else:
            head = res[40:40 + pf] if (pf and res is not None) else b""
            tail = stream[2][0x1B8 + 40:] if stream else b""
            xma = head + tail
            fmt = None
        if len(xma) != size and not memory:
            raise ValueError(f"XMA data {len(xma)} bytes, header says {size}")
        pcm, rate, ch = self.codec.xma_to_pcm(xma, fmt)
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
