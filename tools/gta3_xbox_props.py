#!/usr/bin/env python3
"""Convert the street props of the user's own GTA III Xbox disc image into the
cache folder GTA2's 3D view draws them from (format v1: tools/gta3_xbox/cache.py,
the g3props part).

    python3 tools/gta3_xbox_props.py convert <iso> <outdir>
    python3 tools/gta3_xbox_props.py fixture <outdir>

For the user's own copy of the game only: the disc image is read, never
changed, and the output goes to a local folder outside the repository
(build-macos/bin/gta3-props/ is git-ignored). Standard library only.

What is read from the disc:
  data/gta3.dat      the IDE files it loads, and data/default.ide
  the IDEs           objs/tobj lines (model, txd, draw distances) and the
                     2dfx light entries of each prop
  models/gta3.img    <model>.dff and <txd>.txd of each prop in
                     tools/gta3_xbox/propnames.txt
  models/generic.txd the shared textures, searched after the prop's own TXD

Each atomic is drawn in its own geometry space (the frame chain is ignored:
the IDE's light positions are in that space). The damaged atomic is the first
whose IDE distance is not greater than the one before it; a far LOD between
is dropped. The prelight is kept as is, a second UV set is ignored, and every
sub-mesh has envmap 0 (props are not env-mapped, whatever their specular).
"""
import argparse
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gta3_xbox import cache, ide, img, rw, xdvdfs  # noqa: E402
from gta3_xbox_cars import Textures, read_dict, sha256_file  # noqa: E402

PROG = "gta3_xbox_props"
NAMES_FILE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gta3_xbox", "propnames.txt")
CACHE_FILE = re.compile(r"^(index\.txt|textures\.bin|[^/]+\.g3o)$")
SUFFIX = re.compile(r"_l(\d+)$", re.I)


class Skip(Exception):
    """A prop that is not converted, with the reason."""


def read_names(text):
    return [l.split("#", 1)[0].strip().lower() for l in text.splitlines() if l.split("#", 1)[0].strip()]


# -- geometry -----------------------------------------------------------------

def atomic_index(clump, atomics):
    """{IDE distance index: atomic}: by the frame name's _L<N> suffix, else
    by order (a model without suffix is index 0)."""
    out = {}
    for k, a in enumerate(atomics):
        m = SUFFIX.search(clump.frames[a.frame].name)
        out.setdefault(int(m.group(1)) if m else k, a)
    return out


def make_atomic(role, g, dicts, textures, model):
    uvs = g.uvs or [(0.0, 0.0)] * len(g.positions)
    prelight = g.prelight or [(0, 0, 0, 255)] * len(g.positions)
    verts = [tuple(p) + tuple(uv) + tuple(c) for p, uv, c in zip(g.positions, uvs, prelight)]
    indices, subs = [], []
    for mi, mat in enumerate(g.materials):
        tris = [t for t, m in zip(g.triangles, g.tri_materials) if m == mi]
        if not tris:
            continue
        tex = textures.index(mat.texture, dicts, model) if mat.texture else cache.NO_TEXTURE
        subs.append(cache.SubMesh(len(indices), 3 * len(tris), tex, 0, 0, tuple(mat.rgba)))
        for t in tris:
            indices += t
    return cache.PropAtomic(role, verts, indices, subs)


def prop_model(clump, obj, lights, dicts, textures):
    """The cache.PropModel of a prop clump."""
    by_index = atomic_index(clump, [a for a in clump.atomics if a.geometry.positions and a.geometry.triangles])
    atomics = [(role, by_index[i]) for i, role in ide.atomic_roles(obj.dists) if i in by_index]
    if not atomics:
        raise Skip("no atomic for IDE distance index 0")
    out = [make_atomic(role, a.geometry, dicts, textures, obj.model) for role, a in atomics]
    first = [a for r, a in atomics if r == 0] or [atomics[0][1]]
    pos = first[0].geometry.positions
    lo = tuple(min(p[k] for p in pos) for k in range(3))
    hi = tuple(max(p[k] for p in pos) for k in range(3))
    return cache.PropModel(lo, hi, [cache.PropLight(l.pos, l.rgba, l.corona_size, l.range, l.flash) for l in lights],
                           out)


# -- the conversion -----------------------------------------------------------

def convert_into(iso, folder):
    """Writes the cache into the empty folder; returns the summary lines."""
    names = read_names(open(NAMES_FILE, encoding="latin-1").read())
    with xdvdfs.Disc(iso) as disc:
        sha = sha256_file(iso)
        on_disc = {p.lower(): p for p, _ in disc.list()}
        dat = disc.read("data/gta3.dat").decode("latin-1")
        files = ["data/default.ide"] + [l.split()[1].replace("\\", "/") for l in dat.splitlines()
                                        if l.strip().upper().startswith("IDE ")]
        objs, lights = {}, {}
        for f in files:
            if f.lower() not in on_disc:
                raise ValueError("gta3.dat names %s, which is not on the disc" % f)
            o, l = ide.parse_ide(disc.read(on_disc[f.lower()]).decode("latin-1"), f)
            objs.update(o)
            for k, v in l.items():
                lights.setdefault(k, []).extend(v)
        by_name = {}
        for o in objs.values():
            by_name.setdefault(o.model.lower(), o)
        arc = img.Archive(disc.read("models/gta3.dir"), disc.reader("models/gta3.img"))
        in_arc = {n.lower() for n in arc.names()}
        generic = {}
        if "models/generic.txd" in on_disc:
            generic = read_dict(disc.read("models/generic.txd"), "generic.txd")

        def entry(name):
            return img.unpack_xbox(arc.read(name), name)

        writer = cache.TextureWriter(os.path.join(folder, "textures.bin"))
        try:
            textures = Textures(writer)
            done, skipped, nlights = [], [], 0
            for n in names:
                try:
                    obj = by_name.get(n)
                    if obj is None:
                        raise Skip("not in the loaded IDE files")
                    for f in (obj.model + ".dff", obj.txd + ".txd"):
                        if f.lower() not in in_arc:
                            raise Skip("no %s in gta3.img" % f)
                    own = read_dict(entry(obj.txd + ".txd"), obj.txd + ".txd")
                    clump = rw.read_clump(entry(obj.model + ".dff"), obj.model + ".dff")
                    model = prop_model(clump, obj, lights.get(obj.id, []), (own, generic), textures)
                except Skip as s:
                    skipped.append("%s (%s)" % (n, s))
                    continue
                f = n + ".g3o"
                cache.write_prop(os.path.join(folder, f), model)
                done.append((n, f))
                nlights += len(model.lights)
        finally:
            writer.close()
        cache.write_props_index(os.path.join(folder, "index.txt"), sha, done)

    lines = ["converted %d props, %d lights, %d textures; skipped: %s"
             % (len(done), nlights, writer.count, ", ".join(skipped) or "none")]
    if textures.missing:
        by_model = {}
        for model, name in textures.missing:
            by_model.setdefault(model, []).append(name)
        lines.append("textures not found (drawn untextured): "
                     + "; ".join("%s: %s" % (k, ", ".join(v)) for k, v in by_model.items()))
    return lines


def _is_cache_dir(path):
    """True for a folder this tool wrote (or an empty one)."""
    return all(CACHE_FILE.match(n) and os.path.isfile(os.path.join(path, n)) for n in os.listdir(path))


def write_atomically(outdir, fill):
    """fill(folder) writes into <outdir>.tmp, renamed to outdir when it
    returns. On any failure nothing is left: no <outdir>.tmp, and an earlier
    cache at outdir is kept."""
    outdir = os.path.abspath(outdir)
    tmp, old = outdir + ".tmp", outdir + ".old"
    # A run stopped between its two renames left the earlier cache as .old.
    if not os.path.lexists(outdir) and os.path.isdir(old) and not os.path.islink(old) and _is_cache_dir(old):
        os.rename(old, outdir)
    for p in (outdir, tmp, old):
        if os.path.lexists(p) and not (os.path.isdir(p) and not os.path.islink(p) and _is_cache_dir(p)):
            raise ValueError("%s exists and is not a GTA III props cache folder; not replacing it" % p)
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
    ap = argparse.ArgumentParser(prog="gta3_xbox_props.py",
                                 description="Convert the street props of your own GTA III Xbox disc image for GTA2's 3D view.")
    sub = ap.add_subparsers(dest="cmd", required=True)
    c = sub.add_parser("convert", help="convert the disc image's props into a cache folder")
    c.add_argument("iso")
    c.add_argument("outdir")
    f = sub.add_parser("fixture", help="write a tiny synthetic cache (no disc needed), for tests")
    f.add_argument("outdir")
    args = ap.parse_args(argv)
    try:
        if args.cmd == "convert":
            lines = write_atomically(args.outdir, lambda folder: convert_into(args.iso, folder))
        else:
            write_atomically(args.outdir, lambda folder: cache.props_write(folder, cache.props_fixture()))
            lines = ["wrote the synthetic fixture cache to %s" % args.outdir]
    except (ValueError, OSError) as e:
        print("%s: %s" % (PROG, str(e).replace("\n", " ")), file=sys.stderr)
        return 2
    print("\n".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main())
