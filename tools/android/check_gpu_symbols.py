#!/usr/bin/env python3
"""GTA2 on Android (docs/android.md), stage 2: the 51 symbols the Mac's .m
files (Metal) give its C side are each defined exactly once across the three
Android files that may define them. Run on the Mac after every build
(tools/android/build.sh) and by tools/android/host_tests.sh:

    NM=$NDK_BIN/llvm-nm python3 -I tools/android/check_gpu_symbols.py BUILD_DIR
        lists the globals of BUILD_DIR's objects of src/android/gta2_android_nogpu.c,
        d3d_vulkan.c and gta2_present_vk.c with $NM (default: $NDK_BIN/llvm-nm).

    python3 -I tools/android/check_gpu_symbols.py --listings NOGPU D3D_VULKAN PRESENT_VK
        reads the same from three llvm-nm listings (a test's).

The names are tests/android/mac_gpu_symbols.txt's, one per line. It prints
    gpu symbols: 51 defined once (nogpu <a>, d3d_vulkan <b>, present_vk <c>)
and exits 0; or prints a line per fault to stderr and exits 1, naming the
symbol: defined nowhere, defined more than once, or not on the list - a
global of gta2_android_nogpu.c that is not one of the 51 (that file holds
only them), or a Mac-style name (hle_metal_*, hle_d3d_metal_*, gta2_present_*,
gta2_view3d_*, gta2_display_*, gta2_world_*) in the Vulkan files that is not
one of them (whatever only .m files use gets a Vulkan name, hle_vk_*). Exit 2:
it could not run (no nm, an object or a listing missing).
"""
import os
from pathlib import Path
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
LIST = ROOT / "tests/android/mac_gpu_symbols.txt"
FILES = (("nogpu", "gta2_android_nogpu.c"), ("d3d_vulkan", "d3d_vulkan.c"), ("present_vk", "gta2_present_vk.c"))
MAC_PREFIXES = ("hle_metal_", "hle_d3d_metal", "gta2_present_", "gta2_view3d_", "gta2_display_", "gta2_world_")
DEFINED = set("ABCDGRSTVW")   # llvm-nm's global definitions: absolute, bss, common, data, small, read-only, text, weak


def globals_defined(text):
    """The global symbols an llvm-nm listing defines (each once per line, as listed)."""
    out = []
    for line in text.splitlines():
        words = line.split()
        if len(words) >= 2 and len(words[-2]) == 1 and words[-2] in DEFINED:
            out.append(words[-1])
    return out


def listings_from_build(build):
    nm = os.environ.get("NM") or os.path.join(os.environ.get("NDK_BIN", ""), "llvm-nm")
    texts = []
    for _key, source in FILES:
        obj = Path(build) / "CMakeFiles/gta2_android.dir/src/android" / (source + ".o")
        if not obj.is_file():
            raise RuntimeError("no %s (build the Android target first)" % obj)
        try:
            proc = subprocess.run([nm, str(obj)], capture_output=True, text=True)
        except OSError as error:
            raise RuntimeError("cannot run %s: %s" % (nm, error))
        if proc.returncode != 0:
            raise RuntimeError("%s %s failed: %s" % (nm, obj, proc.stderr.strip()))
        texts.append(proc.stdout)
    return texts


def check(texts):
    """(stdout line or None, fault lines)."""
    names = [line.strip() for line in LIST.read_text().splitlines() if line.strip() and not line.startswith("#")]
    wanted = set(names)
    defined = {key: globals_defined(text) for (key, _source), text in zip(FILES, texts)}
    faults = []
    for name in names:
        where = [key for key, _source in FILES for sym in defined[key] if sym == name]
        if not where:
            faults.append("gpu symbols: FAIL, %s is defined nowhere (nogpu, d3d_vulkan, present_vk)" % name)
        elif len(where) > 1:
            faults.append("gpu symbols: FAIL, %s is defined %d times (%s)" % (name, len(where), ", ".join(where)))
    for key, source in FILES:
        for sym in sorted(set(defined[key]) - wanted):
            if key == "nogpu" or sym.startswith(MAC_PREFIXES):
                faults.append("gpu symbols: FAIL, %s in %s is not on the list (%s)" % (sym, source, LIST.name))
    if faults:
        return None, faults
    counts = {key: sum(1 for sym in defined[key] if sym in wanted) for key, _source in FILES}
    return ("gpu symbols: %d defined once (nogpu %d, d3d_vulkan %d, present_vk %d)"
            % (len(names), counts["nogpu"], counts["d3d_vulkan"], counts["present_vk"])), []


def main(argv):
    try:
        if len(argv) == 4 and argv[0] == "--listings":
            texts = [Path(p).read_text(errors="replace") for p in argv[1:]]
        elif len(argv) == 1 and not argv[0].startswith("-"):
            texts = listings_from_build(argv[0])
        else:
            print("usage: check_gpu_symbols.py BUILD_DIR | --listings NOGPU D3D_VULKAN PRESENT_VK", file=sys.stderr)
            return 2
    except (OSError, RuntimeError) as error:
        print("gpu symbols: cannot check: %s" % error, file=sys.stderr)
        return 2
    line, faults = check(texts)
    if faults:
        print("\n".join(faults), file=sys.stderr)
        return 1
    print(line)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
