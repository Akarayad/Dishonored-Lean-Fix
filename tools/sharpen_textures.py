#!/usr/bin/env python3
"""Makes NativeMods/textures.dat: sharpened copies of Dishonored's own colour textures, same size and format.
usage: sharpen_textures.py <Dishonored folder> <textures.dat> [package name prefix ...]
Only reads the game. Needs numpy and the lzo2 library (Debian: python3-numpy liblzo2-2).
Without prefixes it covers everything. The result is game content: do not commit or share it.

Plain image filtering, no AI: brightness detail is raised, limited to the range of the surrounding pixels so
edges get no halos. Only the largest level is changed (the one seen up close); distant ones could shimmer.
UI, sky, effects and the bump, shine and mask textures are left alone."""
import collections, ctypes, glob, hashlib, os, struct, sys
from multiprocessing import Pool
os.environ.setdefault("OPENBLAS_NUM_THREADS", "1")    # one process per core already
import numpy as np
RADIUS, AMOUNT, LIMIT = 0.8, 0.7, 0.12
SKIP = ("UI", "Effects", "Skybox", "Normal", "Specular", "Lightmap", "Shadowmap", "Cinematic")
SKIP_NAMES = ("sky", "cloud", "fog", "flame", "liquid", "waterfoam", "metalface")  # soft or reflective, but not grouped as such
lzo = ctypes.CDLL("liblzo2.so.2")

def unlzo(src, size):
    d = ctypes.create_string_buffer(size); n = ctypes.c_ulong(size)
    if lzo.lzo1x_decompress_safe(src, ctypes.c_ulong(len(src)), d, ctypes.byref(n), None) or n.value != size: raise ValueError("bad LZO data")
    return d.raw
def chunk(b, o=0):
    tag, block, _, total = struct.unpack_from("<Iiii", b, o)
    if tag != 0x9E2A83C1: raise ValueError("not a compressed chunk")
    k = (total + block - 1) // block; q = o + 16 + 8 * k; out = []
    for i in range(k):
        c, s = struct.unpack_from("<2i", b, o + 16 + 8 * i); out.append(unlzo(b[q:q + c], s)); q += c
    return b"".join(out)

def load(path):
    b = open(path, "rb").read(); u = lambda f, o: struct.unpack_from("<" + f, b, o)
    tag, ver = u("IH", 0)
    if tag != 0x9E2A83C1 or ver != 801: raise ValueError("unexpected package version")
    o = 16 + u("i", 12)[0] + 4; t = u("6i", o); o += 60; o += 4 + 12 * u("i", o)[0] + 8
    n = u("2i", o)[1]; o += 8
    if not n: return b, t
    ch = [u("4i", o + 16 * i) for i in range(n)]; out = bytearray(max(c[0] + c[1] for c in ch)); out[:ch[0][0]] = b[:ch[0][0]]
    for uo, us, co, _ in ch: out[uo:uo + us] = chunk(b, co)
    return bytes(out), t

def scan(path):
    """largest stored level of every texture: name, group, format, w, h, cache file, flags, size, disk size, offset, inline data"""
    d, (nc, no, ec, eo, ic, io) = load(path); u = lambda f, o: struct.unpack_from("<" + f, d, o)
    N = []; o = no
    for _ in range(nc):
        l, = u("i", o); o += 4; n = l if l >= 0 else -2 * l
        N.append(d[o:o + n].decode("latin1" if l >= 0 else "utf-16le").rstrip("\0")); o += n + 8
    I = [N[u("i", io + 28 * i + 20)[0]] for i in range(ic)]; found = []; o = eo
    for _ in range(ec):
        cls = u("i", o)[0]; nm = u("i", o + 12)[0]; sz, at = u("2i", o + 32); o += 48 + 4 * u("i", o + 44)[0] + 20
        if cls >= 0 or I[-cls - 1] != "Texture2D" or not sz: continue
        q = at + 4; P = {}
        while N[u("i", q)[0]] != "None":
            key = N[u("i", q)[0]]; typ = N[u("i", q + 8)[0]]; s = u("i", q + 16)[0]; q += 24; v = None
            if typ == "ByteProperty": q += 8; v = N[u("i", q)[0]] if s == 8 else d[q]
            elif typ == "BoolProperty": q += 1
            elif typ == "IntProperty": v = u("i", q)[0]
            elif typ == "NameProperty": v = N[u("i", q)[0]]
            q += s; P[key] = v
        q += 8; f, _, ds, _ = u("4i", q); q += 16 + (0 if f & 1 else ds); best = None
        k = u("i", q)[0]; q += 4
        for _ in range(k):
            f, size, disk, off = u("4i", q); q += 16; here = q
            if not f & 0x21: q += disk
            w, h = u("2i", q); q += 8
            if size > 0 and not f & 0x20 and (not best or size > best[3]): best = (f, w, h, size, disk, off, None if f & 1 else d[here:here + disk])
        if best: f, w, h, size, disk, off, data = best; found.append((N[nm], str(P.get("LODGroup")), P.get("Format"), w, h, str(P.get("TextureFileCacheName")), f, size, disk, off, data))
    return found

def texture_hash(b):                                    # same as textures.cpp
    a = np.frombuffer(b, "<u8"); h = 14695981039346656037; m = (1 << 64) - 1
    for w in a[np.arange(2048) * len(a) // 2048].tolist(): h = ((h ^ w) * 1099511628211) & m; h ^= h >> 29
    return h

# ---- DXT colour blocks ---------------------------------------------------
def palette(c0, c1, four):
    def rgb(c): c = c.astype(int); r, g, b = c >> 11, c >> 5 & 63, c & 31; return np.stack([r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2], -1)
    a, b = rgb(c0), rgb(c1); f = four[:, None]
    return np.stack([a, b, np.where(f, (2 * a + b) // 3, (a + b) // 2), np.where(f, (a + 2 * b) // 3, 0)], 1)
def split(c): bits = c[:, 1]; return (c[:, 0] & 0xFFFF), (c[:, 0] >> 16), (bits[:, None] >> (2 * np.arange(16, dtype="u4"))) & 3
def decode(c, dxt1):
    c0, c1, ix = split(c); four = c0 > c1 if dxt1 else np.ones(len(c), bool)
    return np.take_along_axis(palette(c0, c1, four), ix[..., None].astype(int), 1), (~four) & (ix == 3).any(1)
def to565(x): x = np.clip(x, 0, 255); return (np.rint(x[:, 0] * 31 / 255).astype("u4") << 11) | (np.rint(x[:, 1] * 63 / 255).astype("u4") << 5) | np.rint(x[:, 2] * 31 / 255).astype("u4")
def encode(px):
    """4-colour blocks: principal axis, then two least-squares refinements; keeps the best"""
    n = len(px); mean = px.mean(1, keepdims=True); z = px - mean; cov = np.einsum("nij,nik->njk", z, z); v = np.ones((n, 3)) * [.3, .6, .1]
    for _ in range(8): v = np.einsum("njk,nk->nj", cov, v); v /= np.maximum(np.linalg.norm(v, axis=1, keepdims=True), 1e-9)
    t = np.einsum("nij,nj->ni", z, v); a = mean[:, 0] + v * t.max(1)[:, None]; b = mean[:, 0] + v * t.min(1)[:, None]
    best = np.full(n, np.inf); out = np.zeros((n, 2), "u4"); W = np.array([1, 0, 2 / 3, 1 / 3])
    for _ in range(3):
        p, q = to565(a), to565(b); c0, c1 = np.maximum(p, q), np.minimum(p, q); same = c0 == c1
        pal = palette(c0, c1, np.ones(n, bool)); e = ((px[:, :, None] - pal[:, None]) ** 2).sum(-1); ix = np.where(same[:, None], 0, e.argmin(2))
        err = np.take_along_axis(e, ix[..., None], 2)[..., 0].sum(1); take = err < best; best[take] = err[take]
        code = np.stack([c0 | c1 << 16, (ix.astype("u4") << (2 * np.arange(16, dtype="u4"))).sum(1, dtype="u4")], 1); out[take] = code[take]
        w = W[ix]; aa, bb, ab = (w * w).sum(1), ((1 - w) ** 2).sum(1), (w * (1 - w)).sum(1); det = aa * bb - ab * ab; ok = np.abs(det) > 1e-6; det = np.where(ok, det, 1)[:, None]
        x, y = np.einsum("ni,nij->nj", w, px), np.einsum("ni,nij->nj", 1 - w, px)
        a, b = np.where(ok[:, None], (x * bb[:, None] - y * ab[:, None]) / det, a), np.where(ok[:, None], (y * aa[:, None] - x * ab[:, None]) / det, b)
    return out, best

def image(px, w, h): return px.reshape(h // 4, w // 4, 4, 4, 3).swapaxes(1, 2).reshape(h, w, 3)
def blocks(im): h, w, _ = im.shape; return im.reshape(h // 4, 4, w // 4, 4, 3).swapaxes(1, 2).reshape(-1, 16, 3)
def sharpen(im):
    L = im @ np.array([.299, .587, .114]); k = np.exp(-np.arange(-3, 4) ** 2 / (2 * RADIUS ** 2)); k /= k.sum()
    P = np.pad(L, 3, "wrap")                            # most of these repeat, so edges must still meet
    blur = sum(k[i] * P[i:i + L.shape[0]] for i in range(7)); blur = sum(k[i] * blur[:, i:i + L.shape[1]] for i in range(7))
    near = np.stack([P[3 + y:3 + y + L.shape[0], 3 + x:3 + x + L.shape[1]] for y in (-1, 0, 1) for x in (-1, 0, 1)]); lo, hi = near.min(0), near.max(0); m = (hi - lo) * LIMIT
    return np.clip(im + (np.clip(L + AMOUNT * (L - blur), lo - m, hi + m) - L)[..., None], 0, 255)
def process(data, fmt, w, h):
    dxt1 = fmt == "PF_DXT1"; raw = np.frombuffer(data, "<u4").reshape(-1, 2 if dxt1 else 4).copy(); c = raw[:, -2:]
    old, clear = decode(c, dxt1); want = blocks(sharpen(image(old.astype(float), w, h))); parts = [encode(want[i:i + 4096]) for i in range(0, len(want), 4096)]
    new, err = (np.concatenate(x) for x in zip(*parts))                             # small pieces stay in the processor cache
    keep = clear | (((old - want) ** 2).sum((1, 2)) <= err)     # see-through blocks, and any the encoder would not improve
    raw[:, -2:] = np.where(keep[:, None], c, new); return raw.astype("<u4").tobytes()

def job(a):
    name, fmt, w, h, tfc, f, size, disk, off, data, wanted = a
    if data is None:
        with open(tfc, "rb") as t: t.seek(off); data = t.read(disk)
    if f & 0x10: data = chunk(data)
    if len(data) != size or size != w * h // (2 if fmt == "PF_DXT1" else 1): raise ValueError(name)
    return name, fmt, w, h, texture_hash(data), wanted, process(data, fmt, w, h) if wanted else None, hashlib.sha256(data).digest()

def main():
    game, out, only = sys.argv[1], sys.argv[2], tuple(p.lower() for p in sys.argv[3:]); root = os.path.join(game, "DishonoredGame")
    tfc = {os.path.basename(p)[:-4]: p for p in glob.glob(root + "/**/*.tfc", recursive=True)}
    pk = [p for p in glob.glob(root + "/**/*.upk", recursive=True) if "ShaderCache" not in p]; todo = {}
    workers = max(1, min(8, (os.cpu_count() or 2) // 2))   # leaves the computer usable
    with Pool(workers) as pool:
        for p, found in zip(pk, pool.imap(scan, pk, 4)):
            here = not only or os.path.basename(p).lower().startswith(only)
            for name, group, fmt, w, h, cache, f, size, disk, off, data in found:
                if fmt not in ("PF_DXT1", "PF_DXT5") or w * h < 128 * 128 or w % 4 or h % 4: continue
                good = name.lower().endswith("_d") and not any(s in group for s in SKIP) and not any(s in name.lower() for s in SKIP_NAMES)
                key = (cache, off) if f & 1 else (name, fmt, w, h, hash(data)); wanted = here and good
                if key not in todo or wanted: todo[key] = (name, fmt, w, h, tfc.get(cache), f, size, disk, off, data, wanted)
        # finished textures go straight to disk: together they are too big to hold in memory
        seen = {}; done = {}; data_of = {}; clash = {}; at = 16 + 32 * sum(t[-1] for t in todo.values())
        with open(out + ".tmp", "wb") as o:
            o.seek(at)
            for name, fmt, w, h, hsh, wanted, new, digest in pool.imap_unordered(job, sorted(todo.values(), key=lambda t: -t[-1]), 4):
                seen.setdefault(hsh, []).append((name, wanted))
                if data_of.setdefault(hsh, digest) != digest: clash[hsh] = 1   # near copies the mod cannot tell apart
                if not wanted: continue
                if hsh in done: continue
                done[hsh] = (w, h, fmt, at, digest, name, len(new)); o.write(new); at += len(new)
            left = sorted({n for hsh in clash if hsh in done for n, _ in seen[hsh]})
            for hsh in clash: done.pop(hsh, None)           # these keep the original
            items = sorted(done.items()); o.seek(0); o.write(struct.pack("<8s2I", b"DMTEX01", len(items), 32))
            for hsh, (w, h, fmt, pos, _, _, size) in items: o.write(struct.pack("<Q4IQ", hsh, w, h, int.from_bytes(fmt[3:].encode(), "little"), size, pos))
        others = sorted({n for hsh in done for n, wanted in seen[hsh] if not wanted and not n.lower().endswith("_d")})
    os.replace(out + ".tmp", out)
    print(f"{len(todo)} textures checked, {len(items)} sharpened, {at / 1e6:.0f} MB; sizes {dict(collections.Counter(max(v[:2]) for v in done.values()))}")
    print("left as originals, too alike to tell apart:", left)
    print("same data also used under other names:", others)
    if os.environ.get("NAMES"): print(sorted(v[5] for v in done.values()))
if __name__ == "__main__": main()
