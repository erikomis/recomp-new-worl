#!/usr/bin/env python3
"""Convert the cars of the user's own GTA III Xbox disc image into the cache
folder GTA2's 3D view draws them from (format v2: tools/gta3_xbox/cache.py).

    python3 tools/gta3_xbox_cars.py convert <iso> <outdir>
    python3 tools/gta3_xbox_cars.py fixture <outdir>       (v1, for the C loader's tests)
    python3 tools/gta3_xbox_cars.py fixture-v2 <outdir>

For the user's own copy of the game only: the disc image is read, never
changed, and the output goes to a local folder outside the repository
(build-macos/bin/gta3-cars/ is git-ignored). Standard library only.

What is read from the disc:
  data/default.ide    the "cars" section (id, model, txd, type, handling,
                      name, class, frequency, level, comprules, wheel model
                      id, wheel scale; only type "car" is converted) and the
                      "objs" section, which names the wheel model ids.
  data/carcols.dat    the colour palette ("col") and each model's colour
                      pairs ("car"), as GTA III's LoadVehicleColours reads
                      them: at most 16 indices (8 pairs) a line, and a
                      later line for a model replaces an earlier one. Only
                      "col", "car" and "end" switch the section.
  models/gta3.img     <model>.dff and <txd>.txd of each car, wheels.txd.
  models/generic.txd  the shared textures (on this disc there is no
                      vehicle.txd).
  models/Generic/wheels.DFF  the wheel models: the atomic "<wheel>_l0" is
                      the wheel's model, as GTA III's model-file loader
                      names it, and it gets a fresh frame there, so its
                      frames' offsets are dropped (an identity transform).

What is kept of a car: an atomic whose frame name contains "_lo"
(removed by the game) or "_vlo" (the far LOD) is dropped; the rest ("*_hi*",
"*_ok*", "extraN") is kept, and so are the "_dam" parts (GTA III hides them
until the car is damaged; re3's CVehicleModelInfo::SetAtomicRendererCB and
HideDamagedAtomicCB). A part has a dam flag and its pair: the _ok part of a
_dam part and back, matched by the name without "_ok" or "_dam". The
bounding box is over the parts that are not _dam. Each part's transform is its frame chain up to, not including, the
clump's root frame (the game sets that to the vehicle's matrix). The
bounding box is over the parts kept (not _dam) after their transforms. The named
dummy points (the cache's "wheel points" block) are the frames named
wheel_*_dummy, in frame order, then GTA III's "headlights" and "taillights"
dummies when the car has them (a reader tells them apart by name: the
wheels start with "wheel_"); each is the frame's model-space position. The fx points "engine" and
"exhaust" are the model's dummies of those names when it has them, else from
the bounding box: the engine at (0, 0.75 max.y, 0.6 max.z), the exhaust at
(0.5 min.x, min.y, 0.2 max.z).

The particle textures (the index's fx lines, FX_TEXTURES below) are taken
from models/particle.txd by name, 2 to 6 a role, in phase order.

The sub-mesh env map follows GTA III's vehicle rule (re3's
CVehicleModelInfo::SetEnvironmentMapCB): a material with specular > 0 is
env mapped, any other is not, MatFX or not. Paint: material colour 60,255,0
is the primary colour, 255,0,175 the secondary.

Textures are looked up by name, ignoring case: a car's own .txd, then
generic.txd; a wheel's in wheels.txd, then generic.txd. Only the textures
the kept parts use are stored, each once, and GTA III's vehicle env map:
"reflection01" of models/particle.txd (re3's CVehicleModelInfo takes it
from there), under its own name, when the disc has it (the summary says).

A bad image (not XDVDFS, a missing file, a damaged LZO block or RenderWare
chunk) stops the conversion with one line naming the problem and exit code
2. The output is written into <outdir>.tmp and renamed only when whole.
"""

import argparse
import hashlib
import math
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gta3_xbox import cache, img, rw, txd, xdvdfs  # noqa: E402

PROG = "gta3_xbox_cars"
IDENTITY = ((1.0, 0.0, 0.0, 0.0), (0.0, 1.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0))
DROPPED_PARTS = ("_lo", "_vlo")
# GTA III's particle sprites of models/particle.txd, per role, in phase order.
FX_TEXTURES = (("smoke", ("smokeII_1", "smokeII_2", "smokeII_3", "smokeII_4")),
               ("fire", ("flame1", "flame5")),
               ("explosion", ("explo01", "explo04", "explo07", "explo10", "explo13")),
               ("flame", ("flame01", "flame05", "flame09", "flame13", "flame17", "flame21")))
LIGHT_DUMMIES = ("headlights", "taillights")
ENV_MAP = "reflection01"            # the cars' env map, in particle.txd (lower case: the dicts' keys)
CARCOLS_SECTIONS = ("col", "car")
MAX_COLOUR_PAIRS = 8                # GTA III reads at most 16 indices a line
CACHE_FILE = re.compile(r"^(index\.txt|textures\.bin|[^/]+\.g3m)$")


class Skip(Exception):
    """A car that is not converted, with the reason."""


# -- the text files -----------------------------------------------------------

def parse_ide(text, name="default.ide"):
    """(cars, wheel names by id). cars: dicts with id, model, txd, type,
    wheel_id and wheel_scale (the last two None if absent)."""
    section, cars, objs = None, [], {}
    for n, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        if "," not in line:
            section = None if line.lower() == "end" else line.lower()
            continue
        f = [x.strip() for x in line.split(",")]
        while f and not f[-1]:
            f.pop()
        try:
            if section == "objs":
                objs[int(f[0])] = f[1]
            elif section == "cars":
                if len(f) < 10:
                    raise ValueError("%d fields" % len(f))
                car = {"id": int(f[0]), "model": f[1], "txd": f[2], "type": f[3].lower(),
                       "wheel_id": None, "wheel_scale": None}
                if car["type"] == "car":
                    if len(f) < 12:
                        raise ValueError("a car without its wheel model id and scale")
                    car["wheel_id"], car["wheel_scale"] = int(f[10]), float(f[11])
                cars.append(car)
        except (ValueError, IndexError) as e:
            raise ValueError("%s line %d: %r: %s" % (name, n, raw.strip(), e)) from None
    return cars, objs


def parse_carcols(text, name="carcols.dat"):
    """{model (lower case): [((r, g, b), (r, g, b))]}."""
    section, palette, pairs = None, [], {}
    for n, raw in enumerate(text.splitlines(), 1):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        words = [w for w in re.split(r"[\s,]+", line) if w]
        if len(words) == 1 and words[0].lower() in CARCOLS_SECTIONS + ("end",):
            section = None if words[0].lower() == "end" else words[0].lower()
            continue
        try:
            if section is None:
                raise ValueError("outside a col or car section")
            if section == "col":
                rgb = tuple(int(w) for w in words[:3])
                if len(rgb) != 3 or any(not 0 <= c <= 255 for c in rgb):
                    raise ValueError("not a colour")
                palette.append(rgb)
            elif section == "car":
                nums = [int(w) for w in words[1:2 * MAX_COLOUR_PAIRS + 1]]
                if len(nums) % 2:
                    raise ValueError("an odd number of colour indices")
                for c in nums:
                    if not 0 <= c < len(palette):
                        raise ValueError("colour %d of %d" % (c, len(palette)))
                pairs[words[0].lower()] = [(palette[a], palette[b]) for a, b in zip(nums[0::2], nums[1::2])]
        except ValueError as e:
            raise ValueError("%s line %d: %r: %s" % (name, n, raw.strip(), e)) from None
    return pairs


# -- geometry -----------------------------------------------------------------

def mat_mul(a, b):
    """a after b, both 3x4 (rows of right, up, at, pos columns)."""
    return tuple(tuple(sum(a[r][k] * b[k][c] for k in range(3)) + (a[r][3] if c == 3 else 0.0)
                       for c in range(4)) for r in range(3))


def apply(m, p):
    return tuple(m[r][0] * p[0] + m[r][1] * p[1] + m[r][2] * p[2] + m[r][3] for r in range(3))


def model_matrices(clump, name):
    """Each frame's transform into the clump's root frame (the root itself
    is the identity: the game puts the vehicle's matrix there)."""
    out = []
    for i, f in enumerate(clump.frames):
        if f.parent < 0:
            out.append(IDENTITY)
        else:
            out.append(mat_mul(out[f.parent], f.matrix))
    if not out:
        raise ValueError("%s: no frames" % name)
    return out


def vertex_normals(g):
    """Smooth normals from the triangles, for a geometry stored without them."""
    acc = [[0.0, 0.0, 0.0] for _ in g.positions]
    for a, b, c in g.triangles:
        pa, pb, pc = g.positions[a], g.positions[b], g.positions[c]
        u = [pb[k] - pa[k] for k in range(3)]
        v = [pc[k] - pa[k] for k in range(3)]
        n = (u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0])
        for i in (a, b, c):
            for k in range(3):
                acc[i][k] += n[k]
    out = []
    for n in acc:
        length = math.sqrt(sum(x * x for x in n))
        out.append(tuple(x / length for x in n) if length > 0 else (0.0, 0.0, 1.0))
    return out


class Textures:
    """Resolves texture names to textures.bin indices, storing each once."""

    def __init__(self, writer):
        self.writer = writer
        self.missing = []           # (model, texture name)

    def index(self, name, dicts, model):
        key = name.lower()
        for d in dicts:
            t = d.get(key)
            if t is not None:
                if t.format not in cache.FORMATS:
                    raise ValueError("texture %r of %s: format %s has no cache format" % (t.name, model, t.format))
                return self.writer.add(cache.Texture(t.name, cache.FORMATS[t.format], t.w, t.h, t.mips,
                                                     t.has_alpha))
        if (model, name) not in self.missing:
            self.missing.append((model, name))
        return cache.NO_TEXTURE


def make_part(name, matrix, g, dicts, textures, model):
    normals = g.normals or vertex_normals(g)
    uvs = g.uvs or [(0.0, 0.0)] * len(g.positions)
    prelight = g.prelight or [(0, 0, 0, 255)] * len(g.positions)
    verts = [tuple(p) + tuple(n) + tuple(uv) + tuple(c) for p, n, uv, c in zip(g.positions, normals, uvs, prelight)]
    indices, subs = [], []
    for mi, mat in enumerate(g.materials):
        tris = [t for t, m in zip(g.triangles, g.tri_materials) if m == mi]
        if not tris:
            continue
        rgb = tuple(mat.rgba[:3])
        paint = 1 if rgb == cache.PAINT_PRIMARY else 2 if rgb == cache.PAINT_SECONDARY else 0
        tex = textures.index(mat.texture, dicts, model) if mat.texture else cache.NO_TEXTURE
        subs.append(cache.SubMesh(len(indices), 3 * len(tris), tex, paint, 1 if mat.specular > 0 else 0,
                                  tuple(mat.rgba)))
        for t in tris:
            indices += t
    flat = tuple(x for row in matrix for x in row)
    return cache.Part(name, flat, verts, indices, subs)


def bbox(parts_with_matrices, what):
    lo, hi = [math.inf] * 3, [-math.inf] * 3
    for matrix, g in parts_with_matrices:
        for p in g.positions:
            q = apply(matrix, p)
            for k in range(3):
                lo[k], hi[k] = min(lo[k], q[k]), max(hi[k], q[k])
    if lo[0] == math.inf:
        raise ValueError("%s: no vertices in the parts kept" % what)
    return tuple(lo), tuple(hi)


def car_model(clump, car, wheel_name, colpairs, dicts, textures):
    mats = model_matrices(clump, car["model"])
    kept = []
    for a in clump.atomics:
        fname = clump.frames[a.frame].name
        if any(s in fname for s in DROPPED_PARTS):
            continue
        kept.append((fname, mats[a.frame], a.geometry))
    if not kept:
        raise Skip("no parts kept")
    parts = [make_part(n, m, g, dicts, textures, car["model"]) for n, m, g in kept]
    for part, (dam, pair) in zip(parts, cache.pair_parts([p.name for p in parts])):
        part.dam, part.pair = dam, pair
    lo, hi = bbox([(m, g) for n, m, g in kept if "_dam" not in n], car["model"])
    def where(i):
        return tuple(mats[i][r][3] for r in range(3))
    points = [(f.name, where(i)) for i, f in enumerate(clump.frames)
              if f.name.startswith("wheel_") and f.name.endswith("_dummy")]
    for light in LIGHT_DUMMIES:
        points += [(f.name, where(i)) for i, f in enumerate(clump.frames) if f.name.lower() == light][:1]
    fx_points = []
    for name, guess in (("engine", (0.0, 0.75 * hi[1], 0.6 * hi[2])),
                        ("exhaust", (0.5 * lo[0], lo[1], 0.2 * hi[2]))):
        found = [where(i) for i, f in enumerate(clump.frames) if f.name.lower() == name]
        fx_points.append((name, found[0] if found else guess))
    return cache.Model(lo, hi, colpairs, wheel_name, car["wheel_scale"], points, parts, fx_points)


def wheel_model(clump, wheel, dicts, textures):
    want = (wheel + "_l0").lower()
    atoms = [a for a in clump.atomics if clump.frames[a.frame].name.lower() == want]
    if len(atoms) != 1:
        raise ValueError("wheels.DFF: %d atomics named %s_l0" % (len(atoms), wheel))
    name, g = clump.frames[atoms[0].frame].name, atoms[0].geometry
    part = make_part(name, IDENTITY, g, dicts, textures, wheel)
    lo, hi = bbox([(IDENTITY, g)], wheel)
    return cache.Model(lo, hi, [], "", 1.0, [], [part])


# -- the conversion -----------------------------------------------------------

def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def read_dict(data, name):
    return {t.name.lower(): t for t in txd.read_txd(data, name)}


def env_map(disc, textures):
    """GTA III's vehicle env map, "reflection01" of models/particle.txd (re3's
    CVehicleModelInfo loads it from there by name for the cars' env-mapped
    materials), stored in textures.bin under its own name like any texture.
    Also stores the particle sprites (FX_TEXTURES) of the same file.
    Returns (what the summary says of the env map, the index's fx lines,
    what the summary says of the sprites)."""
    if not any(p.lower() == "models/particle.txd" for p, _ in disc.list()):
        return "none (no models/particle.txd)", [], "none (no models/particle.txd)"
    particle = read_dict(disc.read("models/particle.txd"), "particle.txd")
    fx, absent = [], []
    for role, names in FX_TEXTURES:
        for n in names:
            if n.lower() in particle:
                textures.index(n, (particle,), "particle")
                fx.append((role, particle[n.lower()].name))
            else:
                absent.append(n)
    counts = ", ".join("%s %d" % (role, sum(1 for r, _ in fx if r == role)) for role, _ in FX_TEXTURES)
    fx_say = counts + ("; not in particle.txd: " + ", ".join(absent) if absent else "")
    if ENV_MAP not in particle:
        return "none (no %s in particle.txd)" % ENV_MAP, fx, fx_say
    textures.index(ENV_MAP, (particle,), "env map")
    return "%s from particle.txd" % particle[ENV_MAP].name, fx, fx_say


def convert_into(iso, folder):
    """Writes the cache into the empty folder; returns the summary lines."""
    with xdvdfs.Disc(iso) as disc:
        sha = sha256_file(iso)
        cars, objs = parse_ide(disc.read("data/default.ide").decode("latin-1"))
        colours = parse_carcols(disc.read("data/carcols.dat").decode("latin-1"))
        arc = img.Archive(disc.read("models/gta3.dir"), disc.reader("models/gta3.img"))
        in_arc = {n.lower() for n in arc.names()}

        def entry(name):
            return img.unpack_xbox(arc.read(name), name)

        generic = {}
        if any(p.lower() == "models/generic.txd" for p, _ in disc.list()):
            generic = read_dict(disc.read("models/generic.txd"), "generic.txd")
        writer = cache.TextureWriter(os.path.join(folder, "textures.bin"))
        try:
            textures = Textures(writer)
            done, skipped, wheels = [], [], []
            for car in cars:
                m = car["model"]
                try:
                    if car["type"] != "car":
                        raise Skip(car["type"])
                    for f in (m + ".dff", car["txd"] + ".txd"):
                        if f.lower() not in in_arc:
                            raise Skip("no %s in gta3.img" % f)
                    wheel = objs.get(car["wheel_id"])
                    if wheel is None:
                        raise ValueError("default.ide: car %s's wheel model id %d is not in objs"
                                         % (m, car["wheel_id"]))
                    own = read_dict(entry(car["txd"] + ".txd"), car["txd"] + ".txd")
                    clump = rw.read_clump(entry(m + ".dff"), m + ".dff")
                    model = car_model(clump, car, wheel, colours.get(m.lower(), []), (own, generic), textures)
                except Skip as s:
                    skipped.append("%s (%s)" % (m, s))
                    continue
                f = m.lower() + ".g3m"
                cache.write_model(os.path.join(folder, f), model, cache.VERSION_2)
                done.append((m, f))
                if wheel not in wheels:
                    wheels.append(wheel)

            env, fx, fx_say = env_map(disc, textures)

            wheel_files = []
            if wheels:
                wclump = rw.read_clump(disc.read("models/Generic/wheels.DFF"), "wheels.DFF")
                wdicts = (read_dict(entry("wheels.txd"), "wheels.txd") if "wheels.txd" in in_arc else {}, generic)
                for w in wheels:
                    f = w.lower() + ".g3m"
                    cache.write_model(os.path.join(folder, f), wheel_model(wclump, w, wdicts, textures),
                                      cache.VERSION_2)
                    wheel_files.append((w, f))
        finally:
            writer.close()
        cache.write_index(os.path.join(folder, "index.txt"), sha, done, wheel_files, fx, cache.VERSION_2)

    lines = ["converted %d cars, %d wheels, %d textures; skipped: %s"
             % (len(done), len(wheel_files), writer.count, ", ".join(skipped) or "none"),
             "env map: " + env,
             "fx textures: " + fx_say]
    if textures.missing:
        by_model = {}
        for model, name in textures.missing:
            by_model.setdefault(model, []).append(name)
        lines.append("textures not found (drawn untextured): "
                     + "; ".join("%s: %s" % (k, ", ".join(v)) for k, v in by_model.items()))
    return lines


def _is_cache_dir(path):
    """True for a folder this tool wrote (or an empty one)."""
    names = os.listdir(path)
    return all(CACHE_FILE.match(n) and os.path.isfile(os.path.join(path, n)) for n in names)


def write_atomically(outdir, fill):
    """fill(folder) writes into <outdir>.tmp, renamed to outdir when it
    returns. On any failure nothing is left: no outdir (an earlier cache
    there is kept), no <outdir>.tmp."""
    outdir = os.path.abspath(outdir)
    tmp, old = outdir + ".tmp", outdir + ".old"
    # A run stopped between its two renames left the earlier cache as .old.
    if not os.path.lexists(outdir) and os.path.isdir(old) and not os.path.islink(old) and _is_cache_dir(old):
        os.rename(old, outdir)
    for p in (outdir, tmp, old):
        if os.path.lexists(p) and not (os.path.isdir(p) and not os.path.islink(p) and _is_cache_dir(p)):
            raise ValueError("%s exists and is not a GTA III cars cache folder; not replacing it" % p)
    for p in (tmp, old):
        if os.path.exists(p):
            shutil.rmtree(p)
    os.makedirs(tmp)
    try:
        result = fill(tmp)
        if os.path.exists(outdir):
            os.rename(outdir, old)
        os.rename(tmp, outdir)
    except BaseException:
        shutil.rmtree(tmp, ignore_errors=True)
        if os.path.exists(old) and not os.path.exists(outdir):
            os.rename(old, outdir)
        raise
    if os.path.exists(old):
        shutil.rmtree(old)
    return result


def main(argv=None):
    ap = argparse.ArgumentParser(prog="gta3_xbox_cars.py",
                                 description="Convert the cars of your own GTA III Xbox disc image for GTA2's 3D view.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("convert", help="convert the disc image's cars into a cache folder")
    c.add_argument("iso")
    c.add_argument("outdir")
    f = sub.add_parser("fixture", help="write a tiny synthetic cache (no disc needed), for tests")
    f.add_argument("outdir")
    f2 = sub.add_parser("fixture-v2", help="write a tiny synthetic v2 cache (dents, engine, fire), for tests")
    f2.add_argument("outdir")
    args = ap.parse_args(argv)
    try:
        if args.cmd == "convert":
            lines = write_atomically(args.outdir, lambda folder: convert_into(args.iso, folder))
        else:
            v2 = args.cmd == "fixture-v2"
            write_atomically(args.outdir, lambda folder: cache.write(folder, cache.fixture_v2() if v2
                                                                     else cache.fixture()))
            lines = ["wrote the synthetic fixture cache to %s" % args.outdir]
    except (ValueError, OSError) as e:
        msg = str(e).replace("\n", " ")
        print("%s: %s" % (PROG, msg), file=sys.stderr)
        return 2
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
