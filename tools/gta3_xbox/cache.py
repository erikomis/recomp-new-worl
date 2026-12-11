"""The GTA III cars cache, formats v1 and v2: the folder tools/gta3_xbox_cars.py
writes from the user's own GTA III Xbox disc and GTA2's 3D view reads. The
writer streams (one model and one texture at a time); the reader checks
every count and size and is used by the tests. No game data is held here.

All files are little-endian.

index.txt (text, LF line ends):
    g3cars 1 <sha256-hex of the disc image>
    car <gta3name> <file>          one per car, in default.ide's order
    wheel <modelname> <file>       one per wheel model

textures.bin:
    'G3TX', u32 version = 1, u32 count, then count x
      char[32] name (NUL-padded, at most 31 bytes)
      u32 format (0 BGRA8, 1 BC1, 2 BC2, 3 BC3)
      u16 w, u16 h, u16 mips, u16 flags (bit 0: has alpha)
      u32 bytes, then the data: every mip, largest first, each
          w x h x 4 bytes (BGRA8) or max(1, w/4) x max(1, h/4) blocks of
          8 (BC1) or 16 (BC2, BC3) bytes, halving w and h (at least 1)
    Two entries may share a name when two dictionaries hold different
    textures under it; models refer to textures by index only.

<name>.g3m (one car or one wheel model):
    'G3MD', u32 version = 1
    f32 bbox_min[3], bbox_max[3]: model space, over the parts kept, after
        their transforms (+Y forward, +Z up, GTA III's units)
    u32 nparts, u32 ncolpairs
    ncolpairs x (u8 r, g, b primary; u8 r, g, b secondary), carcols.dat's,
        at most 8 (as GTA III reads them)
    char[24] wheel model name (empty for none), f32 wheel_scale,
    u32 nwheelpts, nwheelpts x (char[24] dummy name, f32 pos[3]): named
        model-space points, the wheel_*_dummy frames, then "headlights"
        and "taillights" when the car has them (tell them apart by name;
        the wheels' start with "wheel_")
    per part:
      char[24] name
      f32 m[12]: the part-to-model transform, 3 rows of 4, row-major:
          model = (m[0] x + m[1] y + m[2] z + m[3],
                   m[4] x + m[5] y + m[6] z + m[7],
                   m[8] x + m[9] y + m[10] z + m[11])
      u32 nverts, u32 nidx, u32 nsub
      nverts x (f32 pos[3], f32 nrm[3], f32 uv[2], u8 r, g, b, a prelight),
          36 bytes, in the part's own space. Without prelight in the
          model the prelight is 0, 0, 0, 255 (RenderWare adds the prelight
          to the lights: none adds nothing).
      nidx x u16, a triangle list
      nsub x 20 bytes: u32 first, u32 count (in indices, whole triangles),
          u32 tex (an index into textures.bin, 0xFFFFFFFF none), u8 paint
          (0 fixed, 1 primary: material 60,255,0, 2 secondary: 255,0,175),
          u8 envmap (0/1), u16 pad (0), u8 r, g, b, a material colour
Names are NUL-padded; a name fills at most its field's size - 1 bytes.

Format v2 is v1 with these changes only (the writer takes version=2; the
reader takes both):
    index.txt: the first line is "g3cars 2 <sha256>"; new lines
        fx <role> <texname>
      with role in smoke, fire, explosion, flame; the texture is in
      textures.bin by name; several lines per role, in phase order.
    <name>.g3m: version 2. After each part's name: u8 dam (1 when the
      name contains "_dam"), u8 pad[3], i32 pair (a _dam part: the index
      of its _ok part; an _ok part with one: the index of its _dam part;
      else -1; matched by the name with "_ok" or "_dam" removed). After
      the wheel block: u32 nfx, then nfx x (char[24] name, f32 pos[3]):
      the points "engine" and "exhaust".
    textures.bin is unchanged.
"""

import hashlib
import os
import struct
from dataclasses import dataclass, field

__all__ = ["Texture", "SubMesh", "Part", "Model", "Cache", "TextureWriter", "write_model", "read_model",
           "read_textures", "write_index", "read_index", "read", "mip_sizes", "fixture", "fixture_v2", "write",
           "pair_parts", "FORMATS", "NO_TEXTURE", "INDEX_MAGIC", "VERSION", "VERSION_2", "FX_ROLES"]

VERSION = 1
VERSION_2 = 2
FX_ROLES = ("smoke", "fire", "explosion", "flame")
INDEX_MAGIC = "g3cars"
MODEL_MAGIC = b"G3MD"
TEXTURES_MAGIC = b"G3TX"
NO_TEXTURE = 0xFFFFFFFF
FORMATS = {"BGRA8": 0, "BC1": 1, "BC2": 2, "BC3": 3}
PAINT_PRIMARY = (60, 255, 0)
PAINT_SECONDARY = (255, 0, 175)
MAX_COLOUR_PAIRS = 8

_TEX_HEAD = struct.Struct("<32sIHHHHI")          # 48 bytes
_MODEL_HEAD = struct.Struct("<4sI6fII")          # 40 bytes
_WHEEL_HEAD = struct.Struct("<24sfI")            # 32 bytes
_WHEEL_POINT = struct.Struct("<24s3f")           # 36 bytes
_PART_HEAD = struct.Struct("<24s12fIII")         # 84 bytes
_PART_DAM = struct.Struct("<B3xi")               # v2: dam, pad, pair (8 bytes)
_NFX = struct.Struct("<I")
_VERTEX = struct.Struct("<3f3f2f4B")             # 36 bytes
_SUB = struct.Struct("<IIIBBH4B")                # 20 bytes


@dataclass
class Texture:
    name: str
    format: int                     # FORMATS' values
    w: int
    h: int
    mips: list                      # bytes per level, largest first
    has_alpha: bool


@dataclass
class SubMesh:
    first: int
    count: int
    tex: int                        # NO_TEXTURE for none
    paint: int
    envmap: int
    rgba: tuple


@dataclass
class Part:
    name: str
    matrix: tuple                   # 12 floats, 3 rows of 4
    vertices: list                  # (x, y, z, nx, ny, nz, u, v, r, g, b, a)
    indices: list
    subs: list
    dam: int = 0                    # v2: 1 for a "_dam" part
    pair: int = -1                  # v2: the index of the _ok or _dam part it goes with, or -1


@dataclass
class Model:
    bbox_min: tuple
    bbox_max: tuple
    colpairs: list                  # ((r, g, b), (r, g, b))
    wheel_name: str
    wheel_scale: float
    wheel_points: list              # (dummy name, (x, y, z)): wheel_*_dummy, then headlights, taillights
    parts: list
    fx_points: list = field(default_factory=list)   # v2: (name, (x, y, z)): engine, exhaust


@dataclass
class Cache:
    sha256: str
    cars: list                      # (gta3name, file)
    wheels: list                    # (modelname, file)
    models: dict = field(default_factory=dict)      # file -> Model
    textures: list = field(default_factory=list)
    fx: list = field(default_factory=list)          # v2: (role, texture name), in phase order
    version: int = VERSION          # 1 or 2: what write() writes and read() found


def _name(s, size, what):
    b = s.encode("latin-1")
    if len(b) >= size or b"\0" in b:
        raise ValueError("%s %r does not fit char[%d]" % (what, s, size))
    return b


def mip_sizes(fmt, w, h, mips):
    """The byte size of each level of a texture, largest first."""
    out = []
    for _ in range(mips):
        if fmt == FORMATS["BGRA8"]:
            out.append(w * h * 4)
        elif fmt in (FORMATS["BC1"], FORMATS["BC2"], FORMATS["BC3"]):
            out.append(max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * (8 if fmt == FORMATS["BC1"] else 16))
        else:
            raise ValueError("texture format %d is not 0..3" % fmt)
        w, h = max(1, w // 2), max(1, h // 2)
    return out


# -- textures.bin -------------------------------------------------------------

class TextureWriter:
    """Appends textures to textures.bin as they come; close() writes the
    count into the header. Equal textures (same name, format, size, alpha
    and bytes) are stored once; add() returns the entry's index."""

    def __init__(self, path):
        self.path = str(path)
        self._f = open(self.path, "wb")
        self._f.write(struct.pack("<4sII", TEXTURES_MAGIC, VERSION, 0))
        self._seen = {}
        self.count = 0

    def add(self, t):
        sizes = mip_sizes(t.format, t.w, t.h, len(t.mips))
        if [len(m) for m in t.mips] != sizes or not t.mips:
            raise ValueError("texture %r: levels of %s bytes, %dx%d wants %s"
                             % (t.name, [len(m) for m in t.mips], t.w, t.h, sizes))
        if not (0 < t.w < 65536 and 0 < t.h < 65536 and len(t.mips) < 65536):
            raise ValueError("texture %r: %dx%d with %d levels does not fit" % (t.name, t.w, t.h, len(t.mips)))
        h = hashlib.sha256()
        for m in t.mips:
            h.update(m)
        key = (t.name.lower(), t.format, t.w, t.h, len(t.mips), bool(t.has_alpha), h.digest())
        if key in self._seen:
            return self._seen[key]
        self._f.write(_TEX_HEAD.pack(_name(t.name, 32, "texture name"), t.format, t.w, t.h, len(t.mips),
                                     1 if t.has_alpha else 0, sum(sizes)))
        for m in t.mips:
            self._f.write(m)
        self._seen[key] = self.count
        self.count += 1
        return self.count - 1

    def close(self):
        if self._f.closed:
            return
        self._f.seek(8)
        self._f.write(struct.pack("<I", self.count))
        self._f.close()

    def abort(self):
        self._f.close()


class _Bytes:
    """Reads a file's bytes in order; reading past the end fails."""

    def __init__(self, data, name):
        self.d, self.name, self.at = data, name, 0

    def take(self, st):
        if self.at + st.size > len(self.d):
            raise ValueError("%s: truncated: %d bytes wanted at offset %d, %d there"
                             % (self.name, st.size, self.at, len(self.d) - self.at))
        v = st.unpack_from(self.d, self.at)
        self.at += st.size
        return v

    def raw(self, n):
        if self.at + n > len(self.d):
            raise ValueError("%s: truncated: %d bytes wanted at offset %d, %d there"
                             % (self.name, n, self.at, len(self.d) - self.at))
        b = self.d[self.at:self.at + n]
        self.at += n
        return b

    def string(self, b):
        if b"\0" not in b:
            raise ValueError("%s: a name before offset %d is not NUL-terminated" % (self.name, self.at))
        return b.split(b"\0", 1)[0].decode("latin-1")

    def end(self):
        if self.at != len(self.d):
            raise ValueError("%s: %d bytes past the end of the data at offset %d"
                             % (self.name, len(self.d) - self.at, self.at))


def read_textures(path):
    name = os.path.basename(str(path))
    with open(path, "rb") as f:
        r = _Bytes(f.read(), name)
    magic, version, count = r.take(struct.Struct("<4sII"))
    if magic != TEXTURES_MAGIC or version != VERSION:
        raise ValueError("%s: not a v%d texture file (%r, version %d)" % (name, VERSION, magic, version))
    out = []
    for _ in range(count):
        at = r.at
        tname, fmt, w, h, mips, flags, total = r.take(_TEX_HEAD)
        tname = r.string(tname)
        if not w or not h or not mips:
            raise ValueError("%s: texture %r at %d is %dx%d with %d levels" % (name, tname, at, w, h, mips))
        sizes = mip_sizes(fmt, w, h, mips)
        if sum(sizes) != total:
            raise ValueError("%s: texture %r at %d has %d bytes, its levels want %d"
                             % (name, tname, at, total, sum(sizes)))
        out.append(Texture(tname, fmt, w, h, [r.raw(n) for n in sizes], bool(flags & 1)))
    r.end()
    return out


# -- <name>.g3m ---------------------------------------------------------------

def pair_parts(names):
    """v2's (dam, pair) of each part, from the names: "_ok" or "_dam" is
    removed to match a part with its other state (the first of each)."""
    def stem(n):
        return n.replace("_dam", "", 1) if "_dam" in n else n.replace("_ok", "", 1) if "_ok" in n else None
    ok, dam = {}, {}
    for i, n in enumerate(names):
        k = stem(n)
        if k is not None:
            (dam if "_dam" in n else ok).setdefault(k, i)
    out = []
    for n in names:
        k = stem(n)
        other = (ok if "_dam" in n else dam).get(k) if k is not None else None
        out.append((1 if "_dam" in n else 0, -1 if other is None else other))
    return out


def write_model(path, m, version=VERSION):
    if version not in (VERSION, VERSION_2):
        raise ValueError("model version %d is not 1 or 2" % version)
    if len(m.colpairs) > MAX_COLOUR_PAIRS:
        raise ValueError("%d colour pairs, at most %d" % (len(m.colpairs), MAX_COLOUR_PAIRS))
    with open(path, "wb") as f:
        f.write(_MODEL_HEAD.pack(MODEL_MAGIC, version, *m.bbox_min, *m.bbox_max, len(m.parts), len(m.colpairs)))
        for a, b in m.colpairs:
            f.write(bytes(a) + bytes(b))
        f.write(_WHEEL_HEAD.pack(_name(m.wheel_name, 24, "wheel model name"), m.wheel_scale, len(m.wheel_points)))
        for n, pos in m.wheel_points:
            f.write(_WHEEL_POINT.pack(_name(n, 24, "wheel dummy name"), *pos))
        if version == VERSION_2:
            f.write(_NFX.pack(len(m.fx_points)))
            for n, pos in m.fx_points:
                f.write(_WHEEL_POINT.pack(_name(n, 24, "fx point name"), *pos))
        for p in m.parts:
            if len(p.vertices) > 0x10000:
                raise ValueError("part %r has %d vertices, more than u16 indices reach" % (p.name, len(p.vertices)))
            if len(p.matrix) != 12:
                raise ValueError("part %r: a transform of %d floats" % (p.name, len(p.matrix)))
            f.write(_PART_HEAD.pack(_name(p.name, 24, "part name"), *p.matrix,
                                    len(p.vertices), len(p.indices), len(p.subs)))
            if version == VERSION_2:
                if not -1 <= p.pair < len(m.parts):
                    raise ValueError("part %r: pair %d of %d parts" % (p.name, p.pair, len(m.parts)))
                f.write(_PART_DAM.pack(p.dam, p.pair))
            f.write(b"".join(_VERTEX.pack(*v) for v in p.vertices))
            f.write(struct.pack("<%dH" % len(p.indices), *p.indices))
            for s in p.subs:
                f.write(_SUB.pack(s.first, s.count, s.tex, s.paint, s.envmap, 0, *s.rgba))


def read_model(path, n_textures=None):
    """A .g3m file; with n_textures, texture indices are checked too."""
    name = os.path.basename(str(path))
    with open(path, "rb") as f:
        r = _Bytes(f.read(), name)
    magic, version, *box, nparts, ncol = r.take(_MODEL_HEAD)
    if magic != MODEL_MAGIC or version not in (VERSION, VERSION_2):
        raise ValueError("%s: not a v1 or v2 model (%r, version %d)" % (name, magic, version))
    if ncol > MAX_COLOUR_PAIRS:
        raise ValueError("%s: %d colour pairs, at most %d" % (name, ncol, MAX_COLOUR_PAIRS))
    col = struct.Struct("<6B")
    colpairs = []
    for _ in range(ncol):
        c = r.take(col)
        colpairs.append((c[:3], c[3:]))
    wname, wscale, npts = r.take(_WHEEL_HEAD)
    points = []
    for _ in range(npts):
        pname, *pos = r.take(_WHEEL_POINT)
        points.append((r.string(pname), tuple(pos)))
    m = Model(tuple(box[:3]), tuple(box[3:]), colpairs, r.string(wname), wscale, points, [])
    if version == VERSION_2:
        (nfx,) = r.take(_NFX)
        for _ in range(nfx):
            pname, *pos = r.take(_WHEEL_POINT)
            m.fx_points.append((r.string(pname), tuple(pos)))
    for _ in range(nparts):
        at = r.at
        pname, *rest = r.take(_PART_HEAD)
        pname = r.string(pname)
        matrix, (nv, ni, ns) = tuple(rest[:12]), rest[12:]
        dam, pair = 0, -1
        if version == VERSION_2:
            dam, pair = r.take(_PART_DAM)
            if dam > 1 or not -1 <= pair < nparts:
                raise ValueError("%s: part %r at %d: dam %d, pair %d of %d parts" % (name, pname, at, dam, pair, nparts))
        vb = r.raw(_VERTEX.size * nv)
        verts = [_VERTEX.unpack_from(vb, k * _VERTEX.size) for k in range(nv)]
        idx = list(struct.unpack("<%dH" % ni, r.raw(2 * ni)))
        subs = []
        for _ in range(ns):
            first, count, tex, paint, env, _, *rgba = r.take(_SUB)
            subs.append(SubMesh(first, count, tex, paint, env, tuple(rgba)))
        where = "%s: part %r at %d" % (name, pname, at)
        if ni % 3:
            raise ValueError("%s: %d indices are not whole triangles" % (where, ni))
        if any(i >= nv for i in idx):
            raise ValueError("%s: an index past its %d vertices" % (where, nv))
        for s in subs:
            if s.first % 3 or s.count % 3 or s.first + s.count > ni:
                raise ValueError("%s: sub-mesh %d+%d outside its %d indices" % (where, s.first, s.count, ni))
            if s.paint > 2 or s.envmap > 1:
                raise ValueError("%s: sub-mesh paint %d, envmap %d" % (where, s.paint, s.envmap))
            if s.tex != NO_TEXTURE and n_textures is not None and s.tex >= n_textures:
                raise ValueError("%s: texture %d of %d" % (where, s.tex, n_textures))
        m.parts.append(Part(pname, matrix, verts, idx, subs, dam, pair))
    r.end()
    return m


# -- index.txt and the folder -------------------------------------------------

def write_index(path, sha256, cars, wheels, fx=None, version=VERSION):
    fx = fx or []
    if version not in (VERSION, VERSION_2) or (fx and version != VERSION_2):
        raise ValueError("index.txt: version %d with %d fx lines" % (version, len(fx)))
    for role, _ in fx:
        if role not in FX_ROLES:
            raise ValueError("index.txt: fx role %r is not one of %s" % (role, ", ".join(FX_ROLES)))
    for name in [sha256] + [x for pair in cars + wheels + fx for x in pair]:
        if not name or not name.isprintable() or any(c.isspace() for c in name) or "/" in name:
            raise ValueError("index.txt: name %r is empty, holds a space, a '/' or an unprintable byte" % name)
    lines = ["%s %d %s" % (INDEX_MAGIC, version, sha256)]
    lines += ["car %s %s" % c for c in cars]
    lines += ["wheel %s %s" % w for w in wheels]
    lines += ["fx %s %s" % x for x in fx]
    with open(path, "w", encoding="latin-1", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


def _parse_index(path):
    """(version, sha256, cars, wheels, fx)."""
    with open(path, encoding="latin-1", newline="") as f:
        lines = f.read().split("\n")
    if lines and lines[-1] == "":
        lines.pop()
    head = lines[0].split(" ") if lines else []
    if (len(head) != 3 or head[0] != INDEX_MAGIC or head[1] not in (str(VERSION), str(VERSION_2))
            or len(head[2]) != 64):
        raise ValueError("index.txt: first line %r is not 'g3cars 1 <sha256>' or 'g3cars 2 <sha256>'"
                         % (lines[0] if lines else ""))
    version = int(head[1])
    cars, wheels, fx = [], [], []
    for k, line in enumerate(lines[1:], 2):
        f = line.split(" ")
        kinds = ("car", "wheel") + (("fx",) if version == VERSION_2 else ())
        if len(f) != 3 or f[0] not in kinds or not f[1] or not f[2] or "/" in f[2]:
            raise ValueError("index.txt line %d: %r" % (k, line))
        if f[0] == "fx":
            if f[1] not in FX_ROLES:
                raise ValueError("index.txt line %d: %r: fx role %r" % (k, line, f[1]))
            fx.append((f[1], f[2]))
        else:
            (cars if f[0] == "car" else wheels).append((f[1], f[2]))
    return version, head[2], cars, wheels, fx


def read_index(path):
    """(sha256, cars, wheels); the fx lines of a v2 index are in read()."""
    _, sha, cars, wheels, _ = _parse_index(path)
    return sha, cars, wheels


def read(folder):
    """The whole cache folder, checked."""
    version, sha, cars, wheels, fx = _parse_index(os.path.join(folder, "index.txt"))
    c = Cache(sha, cars, wheels, fx=fx, version=version)
    c.textures = read_textures(os.path.join(folder, "textures.bin"))
    for role, tname in fx:
        if tname not in [t.name for t in c.textures]:
            raise ValueError("index.txt: fx %s texture %r is not in textures.bin" % (role, tname))
    for _, f in cars + wheels:
        if f not in c.models:
            c.models[f] = read_model(os.path.join(folder, f), len(c.textures))
    return c


def write(folder, c):
    """A whole Cache into an existing, empty folder."""
    tw = TextureWriter(os.path.join(folder, "textures.bin"))
    try:
        for t in c.textures:
            tw.add(t)
    finally:
        tw.close()
    for f, m in c.models.items():
        write_model(os.path.join(folder, f), m, c.version)
    write_index(os.path.join(folder, "index.txt"), c.sha256, c.cars, c.wheels, c.fx, c.version)


# -- the synthetic fixture (no disc) ------------------------------------------

def fixture():
    """A tiny synthetic cache for the C loader's tests: car "testcar" (2
    parts, 6 named points: 4 wheel_*_dummy, headlights and taillights; 2
    colour pairs) and wheel "testwheel", over one
    2x2 BGRA8 texture with 2 levels. Every float is exact in f32."""
    tex = Texture("testtex", FORMATS["BGRA8"], 2, 2,
                  [bytes([255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 128]),
                   bytes([64, 64, 64, 255])], True)
    up = (0.0, 0.0, 1.0)
    quad = [(-1.0, -2.0, 0.0) + up + (0.0, 0.0) + (0, 0, 0, 255),
            (1.0, -2.0, 0.0) + up + (1.0, 0.0) + (0, 0, 0, 255),
            (1.0, 2.0, 0.0) + up + (1.0, 1.0) + (0, 0, 0, 255),
            (-1.0, 2.0, 0.0) + up + (0.0, 1.0) + (0, 0, 0, 255)]
    chassis = Part("chassis_hi", (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.5), quad,
                   [0, 1, 2, 0, 2, 3],
                   [SubMesh(0, 3, 0, 1, 1, (60, 255, 0, 255)),
                    SubMesh(3, 3, NO_TEXTURE, 2, 0, (255, 0, 175, 255))])
    tri = [(0.0, 0.0, 0.0) + up + (0.0, 0.0) + (10, 20, 30, 255),
           (0.5, 0.0, 0.0) + up + (1.0, 0.0) + (10, 20, 30, 255),
           (0.0, 0.5, 0.0) + up + (0.0, 1.0) + (10, 20, 30, 255)]
    # The bonnet: turned 90 degrees about z (x -> y), moved to (0, 1, 1).
    bonnet = Part("bonnet_hi_ok", (0.0, -1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 0.0, 0.0, 1.0, 1.0), tri,
                  [0, 1, 2], [SubMesh(0, 3, 0, 0, 0, (128, 128, 128, 255))])
    car = Model((-1.0, -2.0, 0.5), (1.0, 2.0, 1.0), [((60, 255, 0), (255, 0, 175)), ((0, 0, 0), (255, 255, 255))],
                "testwheel", 0.75,
                [("wheel_lf_dummy", (-1.0, 1.5, 0.25)), ("wheel_rf_dummy", (1.0, 1.5, 0.25)),
                 ("wheel_lb_dummy", (-1.0, -1.5, 0.25)), ("wheel_rb_dummy", (1.0, -1.5, 0.25)),
                 ("headlights", (0.75, 2.0, 0.5)), ("taillights", (0.75, -2.0, 0.5))],
                [chassis, bonnet])
    disc = [(0.0, -0.5, -0.5, -1.0, 0.0, 0.0, 0.0, 0.0, 0, 0, 0, 255),
            (0.0, 0.5, -0.5, -1.0, 0.0, 0.0, 1.0, 0.0, 0, 0, 0, 255),
            (0.0, 0.0, 0.5, -1.0, 0.0, 0.0, 0.5, 1.0, 0, 0, 0, 255)]
    wheel = Model((0.0, -0.5, -0.5), (0.0, 0.5, 0.5), [], "", 1.0, [],
                  [Part("testwheel_l0", (1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0), disc,
                        [0, 1, 2], [SubMesh(0, 3, 0, 0, 1, (255, 255, 255, 255))])])
    sha = hashlib.sha256(b"g3cars fixture").hexdigest()
    return Cache(sha, [("testcar", "testcar.g3m")], [("testwheel", "testwheel.g3m")],
                 {"testcar.g3m": car, "testwheel.g3m": wheel}, [tex])


def fixture_v2():
    """The v1 fixture as v2: "testcar" gains bonnet_hi_dam (paired with
    bonnet_hi_ok), the points engine and exhaust, and the cache one `fx fire`
    texture ("testfire", 2x2 BGRA8). Every float is exact in f32."""
    c = fixture()
    car = c.models["testcar.g3m"]
    ok = car.parts[1]
    dam_tri = [(0.0, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 90, 80, 70, 255),
               (0.25, 0.0, 0.0, 0.0, 0.0, 1.0, 1.0, 0.0, 90, 80, 70, 255),
               (0.0, 0.25, 0.0, 0.0, 0.0, 1.0, 0.0, 1.0, 90, 80, 70, 255)]
    dam = Part("bonnet_hi_dam", ok.matrix, dam_tri, [0, 1, 2], [SubMesh(0, 3, 0, 0, 0, (64, 64, 64, 255))], 1, 1)
    ok.pair = 2
    car.parts.append(dam)
    car.fx_points = [("engine", (0.0, 1.5, 0.75)), ("exhaust", (-0.5, -2.0, 0.25))]
    c.textures.append(Texture("testfire", FORMATS["BGRA8"], 2, 2,
                              [bytes([0, 128, 255, 255, 0, 160, 255, 255, 0, 192, 255, 255, 0, 224, 255, 255]),
                               bytes([0, 176, 255, 255])], True))
    c.fx = [("fire", "testfire")]
    c.version = VERSION_2
    return c
