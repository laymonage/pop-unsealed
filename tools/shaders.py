"""Shader permutations for the Epilogue's materials -> out/pc/EKShadersPC_dlc.bin (served by src/dlc/shaders.cpp).

The game ships precompiled shaders only: a cache file (PC EKShadersPCCompress.bin, 360 ekshadersxenoncompress.bin and, for the
DLC, ekshadersxenoncompress_dlc.bin) maps a 64-bit permutation key to a blob. A key that is not in the cache draws black or
nothing. The cache also holds the HLSL source of every shader, so the missing keys are compiled here, from the PC cache's own
source, with the compiler the game was built with (d3dx9_39.dll). Shaders built this way are byte-identical to the shipped ones
(`verify`), except for the 64-bit content hashes, which the engine only uses as identity (unique values are made up for new code).

Cache file: u32, u8, then a compressed stream: u64 magic, u16 version, u8 type (2 = LZO2A), u32 chunk size, then per chunk
  u8 1, u32 csize, u32 usize, u32 adler0, data.  Content ("SDB2", platform endian): u32 '1', u32 source count, u32 shader count,
  u32 source offset, u32 table offset; sources: name[64], 16 bytes, text; table (room for 14,000): u32 4, u32 key[2]
  (PC: low word first), u32 variable mask[2] (PC only, not looked at), u32 offset, u32 size.
Key: bits 0..7 = shader family, then the family's variables from bit 8 up in the order the exe registers them (FAMILIES below,
  from 0x4CBF30 / 0xAFD780 (widths) and 0x4D5FB8.. / 0xAFDD26.. (order)). A variable that is 0 is not defined at all.
Blob: u16 0xBEEF, u8 constant states, u8 named states, u8 PS samplers, u8 VS samplers, u16 0, u32 VS size, u32 PS size,
  u64 VS hash, u64 PS hash, u32 VS instructions + 1, u32 PS instructions, u32 flags (4 shadow map, 1 depth buffer), u32 0; VS; PS;
  constant states {u32 D3DRS, u32 value}; samplers in constant-table order {name, texture, u32 register, u32 border, u32 states,
  u32 n, n * {name, u32}}; names of the named states.  States come from the technique block, so they are copied from a shipped
  blob of the same family with the same values of the variables that block tests (STATE_VARS).

Usage: python tools/shaders.py build  [--pc-dir DIR] [--dlc-dir DIR] [--out FILE] [--jobs N]
       python tools/shaders.py verify [--share I/N]    recompile every shipped shader of the supported families and compare
       python tools/shaders.py key HEX...              decode keys
"""
from __future__ import annotations

import argparse
import concurrent.futures as cf
import hashlib
import os
import re
import struct
import subprocess
import sys
import threading
from collections import Counter, defaultdict

import lzo2a
import portdata
from objindex import DLC_DIR, PC_DIR, ROOT

PC_CACHE, X360_CACHE, DLC_CACHE = "ekshaderspccompress.bin", "ekshadersxenoncompress.bin", "ekshadersxenoncompress_dlc.bin"
PS3_DLC_CACHE = "ekshadersps3compress_dlc.bin"  # has 3 keys less than the 360's; the shaders built from it are the same
HOST_SRC = os.path.join(ROOT, "tools", "native", "fxhost.cpp")
HOST_EXE = os.path.join(ROOT, "out", "build", "fxhost", "fxhost.exe")
OUT = os.path.join(ROOT, "out", "pc", "EKShadersPC_dlc.bin")
FLAGS = 0x1008  # D3DXSHADER_ENABLE_BACKWARDS_COMPATIBILITY | D3DXSHADER_PACKMATRIX_ROWMAJOR

# family -> (source file, "VARIABLE[:bits] ..." in key order)
FAMILIES = {
    0x4D: ("ekgeneric.fx", """SKN LIT FOG VTXCOL DEPTHOUT ENVMAP DIRLIGHTS:2 OMNILIGHTS:2 SPOTLIGHTS:2 SHADOWS NEEDDEPTH ALPHATEST
        UVCHANNEL2 SHADERCONFIG:4 SKINMORPH INVERTALPHA INDIRECTLIGHTING CUSTOMALPHA1 CUSTOMALPHA2 CORRUPTION:2 EKPOPMATERIAL
        EKPOPMAT_USESPHERICNORMALS EKPOPMAT_USEPARALLAX EKPOPMAT_USEDIRTALPHABLEND EKPOPMAT_USEDIFFUSE1ALPHA
        EKPOPMAT_USEDIFFUSE2ALPHA RIMLIGHTING SHADOWMAP USEUNCOMPRESSEDNORMALS GPUNOISE GPUNOISE_CLAMPING GPUNOISE_VTXATT
        GPUNOISE_NOISETYPE:2 DIFFUSERAMP OUTLINE CHARACTERAMBIENTCUBE USECUSTOMLAYERBLEND USEVERTEXAMBIENTOCCLUSION
        USE_FALLOFFEXTEND SKYBLEND USELAYER USENORMALMAP USESPECULAR"""),                                # FAM_POPMATERIAL
    0x19: ("ekgoo.fx", """FOG DEPTHOUT ENVMAP DIRLIGHTS:2 OMNILIGHTS:2 SPOTLIGHTS:2 SHADOWS NEEDDEPTH SHADERCONFIG:4 INVERTALPHA
        CUSTOMALPHA1 EKPOPMAT_USESPHERICNORMALS EKPOPMAT_USEPARALLAX EKPOPMAT_USEDIRTALPHABLEND EKPOPMAT_USEDIFFUSE1ALPHA
        SHADOWMAP GPUNOISE GPUNOISE_CLAMPING GPUNOISE_VTXATT GPUNOISE_NOISETYPE:2 DIFFUSERAMP CHARACTERAMBIENTCUBE
        GOOMATERIAL_ATTRACTOR GOOMATERIAL_ATTRACTORCLAMPING GOOMATERIAL_ATTRACTORVTXATT GOOMATERIAL_REPULSOR
        GOOMATERIAL_REPULSORNOISE GOOMATERIAL_REPULSORVTXATT CORRUPTION:2 ZFADE LIT USEUNCOMPRESSEDNORMALS USENORMALMAP"""),  # FAM_GOO
    0x04: ("ekgeneric.fx", """SKN LIT FOG VTXCOL DEPTHOUT DIFFUSEMAP ENVMAP DIRLIGHTS:2 OMNILIGHTS:2 SPOTLIGHTS:2 SHADOWS ALPHATEST
        NEEDDEPTH L16HEIGHTMAP HABITAT HABITATCOUNT:3 UVCHANNEL2 SHADERCONFIG:4 SKINMORPH INVERTALPHA INDIRECTLIGHTING SHADOWMAP
        USEUNCOMPRESSEDNORMALS CHARACTERAMBIENTCUBE BIASEDSOURCE INITIALLUMINANCE MERGETEXTURES"""),
    0x07: ("eksprites.fx", """VELORIENTATION FADEALPHA FADEDOWN LIT FOG DIFFUSEMAP ZFADE NEARFADE ALPHATEST DEPTHOUT SHADERCONFIG:4
        NEEDDEPTH SHADOWS PEREMITTERSHADOWS PARTICLEFOG LOCKONATBIRTH PARTICLEVERTEXLIGHTING"""),
}
# Variables the engine sets from the lights, fog and render pass; the others describe the material.
SCENE_VARS = ("LIT FOG DEPTHOUT DIRLIGHTS OMNILIGHTS SPOTLIGHTS SHADOWS NEEDDEPTH ALPHATEST SHADERCONFIG INVERTALPHA INDIRECTLIGHTING "
              "SHADOWMAP OUTLINE ZFADE SKYBLEND PEREMITTERSHADOWS PARTICLEFOG").split()
STATE_VARS = "SHADOWMAP DEPTHOUT NEEDDEPTH OUTLINE SKYBLEND".split()
FAMILIES = {f: (src, [(v.partition(":")[0], int(v.partition(":")[2] or 1)) for v in names.split()])
            for f, (src, names) in FAMILIES.items()}


def unpack_key(key: int) -> dict:
    pos, out = 8, {}
    for name, bits in FAMILIES[key & 0xFF][1]:
        out[name] = (key >> pos) & ((1 << bits) - 1)
        pos += bits
    return out


def pack_key(family: int, values: dict) -> int:
    pos, key = 8, family
    for name, bits in FAMILIES[family][1]:
        key |= values.get(name, 0) << pos
        pos += bits
    return key


# ---------------------------------------------------------------- cache files

class Cache:
    def __init__(self, path):
        raw, pos, out = open(path, "rb").read(), 20, bytearray()
        while pos < len(raw) and raw[pos] == 1:
            cs, us, _ = struct.unpack_from("<III", raw, pos + 1)
            chunk = raw[pos + 13:pos + 13 + cs]
            pos += 13 + cs
            out += chunk if cs == us else lzo2a.decompress(chunk, us)
        self.data = bytes(out)
        self.e = "<" if self.data[:4] == b"SDB2" else ">"
        _, self.nsrc, count, src, table = struct.unpack_from(self.e + "5I", self.data, 4)
        self.src_range = (src, table)
        self.index = {}
        for i in range(count):
            _, a, b, _, _, off, size = struct.unpack_from(self.e + "7I", self.data, table + 28 * i)
            self.index[(b << 32 | a) if self.e == "<" else (a << 32 | b)] = (off, size)

    def __getitem__(self, key):
        off, size = self.index[key]
        return self.data[off:off + size]

    def sources(self) -> dict:
        """file name -> text (the records carry no size, so the next name delimits them)"""
        pos, end = self.src_range
        rx, out = re.compile(rb"ek[A-Za-z0-9_]+\.[a-z]{1,5}\0{4,}"), {}
        for i in range(self.nsrc):
            m = rx.search(self.data, pos + 80, end) if i < self.nsrc - 1 else None
            stop = m.start() if m else end
            out[self.data[pos:pos + 64].split(b"\0")[0].decode()] = self.data[pos + 80:stop].rstrip(b"\0")
            pos = stop
        return out


def expand(sources: dict, name: str) -> bytes:
    """Source with its #includes inlined and the technique block (engine syntax) removed."""
    def inc(m):
        return b"\r\n" + body(m.group(1).decode().lower()) + b"\r\n"

    def body(n):
        return re.sub(rb'^[ \t]*#include\s+"(?:[^"]*[/\\])?([^"/\\]+)"', inc, sources[n], flags=re.M)
    text = body(name)
    return text[:text.rindex(b"technique")]


# ---------------------------------------------------------------- D3D9 bytecode

def tokens(code):
    """(opcode, token index, words) for every instruction, comments skipped"""
    w = struct.unpack("<%dI" % (len(code) // 4), code)
    i = 1
    while w[i] != 0xFFFF:
        op = w[i] & 0xFFFF
        if op == 0xFFFE:
            i += 1 + ((w[i] >> 16) & 0x7FFF)
            continue
        yield op, i, w
        i += 1 + ((w[i] >> 24) & 0xF)


def instruction_count(code):
    return sum(op not in (0x1F, 0x51, 0x30, 0x2F) for op, _, _ in tokens(code))  # dcl, def, defi, defb


def ps_inputs(code):
    """VTXOUT_<semantic><index> for each input the pixel shader declares: the vertex shader only writes those"""
    names, out = {5: "TEXCOORD", 10: "COLOR"}, []
    for op, i, w in tokens(code):
        if op == 0x1F and ((w[i + 2] >> 28) & 7 | (w[i + 2] >> 8) & 0x18) == 1:
            out.append("VTXOUT_%s%d" % (names[w[i + 1] & 0x1F], (w[i + 1] >> 16) & 0xF))
    return out


def ps_samplers(code):
    """(name, register) of the samplers in the constant table, in table order"""
    size, _, _, count, ofs = struct.unpack_from("<5I", code, 12)
    out = []
    for i in range(count):
        name, regset, reg = struct.unpack_from("<IHH", code, 12 + ofs + 20 * i)
        if regset == 3:
            out.append((code[12 + name:code.index(b"\0", 12 + name)].decode(), reg))
    return out


# ---------------------------------------------------------------- compiler host

def visual_studio():
    where = os.path.join(os.environ["ProgramFiles(x86)"], "Microsoft Visual Studio", "Installer", "vswhere.exe")
    return subprocess.run([where, "-latest", "-products", "*", "-property", "installationPath"], capture_output=True, text=True,
                          check=True).stdout.strip()


def build_host():
    # the release has the program but not its source
    if os.path.exists(HOST_EXE) and (not os.path.exists(HOST_SRC) or os.path.getmtime(HOST_EXE) > os.path.getmtime(HOST_SRC)):
        return
    d = os.path.dirname(HOST_EXE)
    os.makedirs(d, exist_ok=True)
    bat = os.path.join(d, "build.bat")
    with open(bat, "w") as fh:
        fh.write('@call "%s\\VC\\Auxiliary\\Build\\vcvars32.bat" >nul\n@cl /nologo /O2 /EHsc /MT /Fefxhost.exe "%s"\n' % (
            visual_studio(), os.path.abspath(HOST_SRC)))
    subprocess.run(["cmd", "/c", bat], cwd=d, check=True)


class Host:
    """One fxhost.exe process (32-bit: the x87 rounding of the original compiler run matters for the constants)."""

    def __init__(self):
        self.p = subprocess.Popen([HOST_EXE], stdin=subprocess.PIPE, stdout=subprocess.PIPE)

    def compile(self, text, macros, entry, profile):
        def s(b): return struct.pack("<I", len(b)) + b
        req = s(text) + s(entry) + s(profile) + struct.pack("<II", FLAGS, len(macros))
        self.p.stdin.write(req + b"".join(s(a.encode()) + s(str(v).encode()) for a, v in macros))
        self.p.stdin.flush()
        self.p.stdout.read(4)
        code, err = (self.p.stdout.read(struct.unpack("<I", self.p.stdout.read(4))[0]) for _ in range(2))
        if not code:
            raise ValueError(err.decode("latin1"))
        return code


# ---------------------------------------------------------------- blobs

def parse_blob(b):
    h = struct.unpack_from("<HBBBBHIIQQIIII", b)
    pos = 48 + h[6] + h[7]
    consts = b[pos:pos + 8 * h[1]]
    pos += len(consts)
    samplers = {}
    for _ in range(h[3] + h[4]):
        start = pos
        end = b.index(b"\0", b.index(b"\0", pos) + 1) + 1  # sampler name, texture name
        name = b[start:b.index(b"\0", start)].decode()
        pos = end + 16
        for _ in range(struct.unpack_from("<I", b, end + 12)[0]):
            pos = b.index(b"\0", pos) + 5
        samplers[name] = (b[start:end], b[end + 4:pos])  # around the register number
    return h, b[48:48 + h[6]], b[48 + h[6]:48 + h[6] + h[7]], consts, samplers, b[pos:]


class Builder:
    def __init__(self, pc: Cache):
        self.pc = pc
        src = pc.sources()
        self.text = {f: expand(src, name) for f, (name, _) in FAMILIES.items()}
        self.states, self.samplers, self.hashes = {}, {}, {}
        for key in pc.index:
            f = key & 0xFF
            if f not in FAMILIES:
                continue
            h, vs, ps, consts, samplers, names = parse_blob(pc[key])
            self.states.setdefault((f, self.state_class(key)), (h[1], h[2], consts, names))
            for n, rec in samplers.items():
                self.samplers.setdefault((f, n), rec)
                self.samplers.setdefault(n, rec)
            self.hashes[vs], self.hashes[ps] = h[8], h[9]
        self.used = set(self.hashes.values())
        self.local = threading.local()

    @staticmethod
    def state_class(key):
        v = unpack_key(key)
        return tuple(v.get(n, 0) for n in STATE_VARS)

    def hash(self, code):
        """The shipped hash when the game already has this shader, else a unique one."""
        if code in self.hashes:
            return self.hashes[code]
        h = int.from_bytes(hashlib.sha1(code).digest()[:8], "little")
        assert h not in self.used
        return h

    def build(self, key) -> bytes:
        if not hasattr(self.local, "host"):
            self.local.host = Host()
        f, host = key & 0xFF, self.local.host
        macros = [("PC", 1)] + [(n, v) for n, v in unpack_key(key).items() if v]
        ps = host.compile(self.text[f], macros, b"PSMain", b"ps_3_0")
        vs = host.compile(self.text[f], macros + [(n, 1) for n in ps_inputs(ps)], b"VSMain", b"vs_3_0")
        nconst, nnames, consts, names = self.states[f, self.state_class(key)]
        samplers = ps_samplers(ps)
        used = {n for n, _ in samplers}
        out = struct.pack("<HBBBBHIIQQIIII", 0xBEEF, nconst, nnames, len(samplers), 0, 0, len(vs), len(ps), self.hash(vs), self.hash(ps),
                          instruction_count(vs) + 1, instruction_count(ps),
                          4 * ("ShadowSampler" in used) + ("g_DepthBufferSampler" in used), 0) + vs + ps + consts
        for n, reg in samplers:
            head, tail = self.samplers.get((f, n)) or self.samplers[n]
            out += head + struct.pack("<I", reg) + tail
        return out + names


def scene(key):
    """(family, values of the scene variables) of a key, None for other families"""
    if key & 0xFF in FAMILIES:
        v = unpack_key(key)
        return key & 0xFF, tuple((n, v[n]) for n in SCENE_VARS if n in v)


def wanted_keys(pc: Cache, dlc: Cache, scene_keys):
    """Every DLC material x every combination of the scene variables that the shipped caches use with that family (scene_keys: the
    combinations that only the 360 main game has).

    The PC renderer asks for permutations the 360 never uses (depth pre-pass, shadows off, other light counts), so the DLC keys
    alone are not enough."""
    scenes, materials = defaultdict(set), defaultdict(set)
    for key in [*pc.index, *scene_keys, *dlc.index]:
        f = key & 0xFF
        if f not in FAMILIES:
            if key in dlc.index:
                raise SystemExit("DLC shader %016x is of an unsupported family" % key)
            continue
        v = unpack_key(key)
        scenes[f].add(scene(key)[1])
        if key in dlc.index:
            materials[f].add(tuple((n, x) for n, x in v.items() if n not in SCENE_VARS))
    keys = set(dlc.index) | {pack_key(f, dict(m + s)) for f in materials for m in materials[f] for s in scenes[f]}
    return keys - set(pc.index)


def compiler_data(b: Builder) -> bytes:
    """What src/dlc/shaders.cpp needs to compile a permutation itself (format: see there)."""
    def u(v): return struct.pack("<I", v)
    def s(x): return u(len(x)) + x
    out = u(len(FAMILIES))
    for f, (_, variables) in FAMILIES.items():
        out += u(f) + s(b.text[f]) + u(len(variables)) + b"".join(s(n.encode()) + u(bits) for n, bits in variables)
        states = [(c, v) for (g, c), v in b.states.items() if g == f]
        out += u(len(states))
        for cls, (nconst, nnames, consts, names) in states:
            out += u(sum(1 << i for i, x in enumerate(cls) if x)) + u(nconst) + u(nnames) + s(consts) + s(names)
        names = sorted(n for n in b.samplers if isinstance(n, str))
        out += u(len(names))
        for n in names:
            head, tail = b.samplers.get((f, n)) or b.samplers[n]
            out += s(n.encode()) + s(head) + s(tail)
    return out


def run(builder, keys, jobs, each):
    with cf.ThreadPoolExecutor(jobs) as ex:
        futs = {ex.submit(builder.build, k): k for k in keys}
        for n, fut in enumerate(cf.as_completed(futs), 1):
            try:
                each(futs[fut], fut.result(), None)
            except ValueError as x:
                each(futs[fut], None, str(x))
            if n % 50 == 0:
                print("  %d / %d" % (n, len(futs)), file=sys.stderr, flush=True)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("cmd", choices=("build", "verify", "key", "host"))
    ap.add_argument("keys", nargs="*")
    ap.add_argument("--pc-dir", default=PC_DIR)
    ap.add_argument("--dlc-dir", default=DLC_DIR)
    ap.add_argument("--out", default=OUT)
    ap.add_argument("--share", default="0/1", help="verify: only every N-th shader, starting at I")
    ap.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 4))
    a = ap.parse_args()
    if a.cmd == "key":
        for k in a.keys:
            print(k, {n: v for n, v in unpack_key(int(k, 16)).items() if v})
        return
    build_host()
    if a.cmd == "host":  # only the compiler host, for a release
        return
    pc = Cache(os.path.join(a.pc_dir, PC_CACHE))
    b = Builder(pc)
    failed, done = [], {}

    if a.cmd == "verify":
        i, n = map(int, a.share.split("/"))
        keys = sorted(k for k in pc.index if k & 0xFF in FAMILIES)[i::n]
        r = Counter()

        def check(key, blob, err):
            r["failed" if err else "same" if blob == pc[key] else "DIFFERENT"] += 1
            if err or blob != pc[key]:
                print("%016x" % key, err or "differs")
        run(b, keys, a.jobs, check)
        print("verify:", dict(r), "of", len(keys))
        sys.exit(r["same"] != len(keys))

    path = os.path.join(a.dlc_dir, DLC_CACHE)
    dlc = Cache(path if os.path.exists(path) else os.path.join(a.dlc_dir, PS3_DLC_CACHE))
    keys = wanted_keys(pc, dlc, [int(k, 16) for k in portdata.tables()["scene_keys"]])
    print("building %d shaders (%d of the %d DLC keys, the rest are PC-only variants)" % (
        len(keys), len(set(dlc.index) & keys), len(dlc.index)))

    def keep(key, blob, err):
        if err:
            failed.append((key, err))
        else:
            done[key] = blob
    run(b, sorted(keys), a.jobs, keep)
    for key, err in sorted(failed)[:20]:
        print("%016x not compiled: %s" % (key, err.strip().splitlines()[0]))
    lost = [k for k, _ in failed if k in dlc.index]
    if lost:
        sys.exit("%d of the DLC's own shaders do not compile" % len(lost))
    hashes = defaultdict(set)
    for blob in done.values():
        h, vs, ps = parse_blob(blob)[:3]
        hashes[h[8]].add(vs)
        hashes[h[9]].add(ps)
    assert all(len(v) == 1 for v in hashes.values()), "hash collision"
    pos = 16 + 16 * len(done)
    body, parts = bytearray(), []
    for key in sorted(done):
        parts.append(struct.pack("<4I", key & 0xFFFFFFFF, key >> 32, pos + len(body), len(done[key])))
        body += done[key] + bytes(-len(done[key]) % 16)
    with open(a.out, "wb") as fh:
        fh.write(b"RPSH" + struct.pack("<III", 2, len(done), pos + len(body)) + b"".join(parts) + body + compiler_data(b))
    print("%s: %d shaders, %.1f MB, %d combinations do not compile" % (a.out, len(done), (pos + len(body)) / 1e6, len(failed)))


if __name__ == "__main__":
    main()
