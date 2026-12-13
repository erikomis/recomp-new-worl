#!/usr/bin/env python3
"""GTA2 on Android (docs/android.md): the smoke test's judge, run on the Mac.

    python3 -I tools/android/smoke_check.py state FILE frontend|game|quit
        exit 0 when an entry of the state log FILE matches: frontend means
        frontend == 1, game means frontend == 0 and game_state == 1, quit means
        quit_prompt == 1; exit 1 otherwise (no such entry, or no file yet).

    python3 -I tools/android/smoke_check.py count FILE
        prints how many "state" entries the state log FILE holds (smoke.sh
        notes it at the start and end of the walk).

    python3 -I tools/android/smoke_check.py verdict DIR
        judges the evidence tools/android/smoke.sh left in DIR: one line per
        check, "check <name>: ok" or "check <name>: FAIL (<why>)", then the
        frames drawn a second while walking, then "SMOKE PASS" (exit 0) or
        "SMOKE FAIL: <name>, <name>" (exit 1).

DIR holds gta2.log, state.jsonl, logcat.txt, audio.txt (dumpsys audio during
the walk), uid.txt (cmd package list packages -U), ini.txt (the game's ini on
the tablet), walk_lines.txt ("A B": the log's line counts when the walk began
and ended), walk_states.txt ("A B": the same for the state log's entries),
alive.txt ("LAUNCH NOW": the app's pid at launch and from pidof just before
its stop; NOW empty when it was gone) and the screenshots frontend.png, game.png, walk.png and quit.png.
The walk check is tools/audit_gta2_macos.py's own movement check. Standard
library only: the PNGs are read with zlib.
"""
import configparser
import json
from pathlib import Path
import re
import struct
import sys
import zlib


SHOTS = ("frontend", "game", "walk", "quit")
GRID = 64                 # a GRID x GRID sample of each screenshot
MIN_COLOURS = 16          # distinct colours on the grid: fewer is a black or a blank screen
MIN_STEPS = 3             # distinct positions among the held-move entries of the walk
MIN_SPREAD = 8.0          # the grid's brightness standard deviation (0-255): less is one flat colour
WINDOW = 5                # HLE_PRESENTTRACE's [screen] lines each count about 5 s of frames
SCREEN_LINE = re.compile(r"^\[screen\] .*\((\d+) of them flips\)")
CRASH_LOG = ("fault: signal", "hle_fatal", "[watchdog]", "cannot reserve")
CRASH_LOGCAT = ("Fatal signal",)
CHANNELS = {0: 1, 2: 3, 4: 2, 6: 4}   # PNG colour type: bytes a pixel at bit depth 8


def read_states(path):
    """The "state" entries of a state log; a torn or foreign line is skipped. [] when there is no file."""
    entries = []
    try:
        text = Path(path).read_text(errors="replace")
    except OSError:
        return entries
    for line in text.splitlines():
        try:
            entry = json.loads(line)
        except ValueError:
            continue
        if isinstance(entry, dict) and entry.get("kind") == "state":
            entries.append(entry)
    return entries


def is_frontend(e):
    return e.get("frontend") == 1


def is_game(e):
    return e.get("frontend") == 0 and e.get("game_state") == 1


def is_quit(e):
    return e.get("quit_prompt") == 1


STATE_TESTS = {"frontend": is_frontend, "game": is_game, "quit": is_quit}


def _paeth_row(raw, prev, bpp):
    out = bytearray(raw)
    for i in range(min(bpp, len(out))):
        out[i] = (out[i] + prev[i]) & 255          # no left pixel: a = c = 0, the predictor is b
    for i in range(bpp, len(out)):
        a, b, c = out[i - bpp], prev[i], prev[i - bpp]
        p = a + b - c
        pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
        out[i] = (out[i] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
    return out


def _up_row(raw, prev):
    # Bytewise (raw + prev) mod 256 on whole rows at once: add the low 7 bits, then the top bits by xor.
    n = len(raw)
    if not n:
        return bytearray()
    low, high = int.from_bytes(b"\x7f" * n, "big"), int.from_bytes(b"\x80" * n, "big")
    x, y = int.from_bytes(raw, "big"), int.from_bytes(prev, "big")
    return bytearray((((x & low) + (y & low)) ^ ((x ^ y) & high)).to_bytes(n, "big"))


def _sub_row(raw, bpp):
    out = bytearray(raw)
    for i in range(bpp, len(out)):
        out[i] = (out[i] + out[i - bpp]) & 255
    return out


def _average_row(raw, prev, bpp):
    out = bytearray(raw)
    for i in range(len(out)):
        a = out[i - bpp] if i >= bpp else 0
        out[i] = (out[i] + ((a + prev[i]) >> 1)) & 255
    return out


def read_png(path):
    """(width, height, rows): an 8-bit grey, grey+alpha, RGB or RGBA PNG, not interlaced, its rows unfiltered
    (filter types 0-4) into bytes. Raises ValueError for anything else."""
    data = Path(path).read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    pos, idat, header = 8, [], None
    while pos + 8 <= len(data):
        length, kind = struct.unpack(">I4s", data[pos:pos + 8])
        body = data[pos + 8:pos + 8 + length]
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            idat.append(body)
        elif kind == b"IEND":
            break
        pos += 12 + length
    if header is None:
        raise ValueError("no IHDR")
    width, height, depth, colour, _compression, _filter, interlace = header
    if depth != 8 or colour not in CHANNELS or interlace:
        raise ValueError("depth %d, colour type %d, interlace %d: not read here" % (depth, colour, interlace))
    bpp = CHANNELS[colour]
    stride = width * bpp
    raw = zlib.decompress(b"".join(idat))
    if len(raw) < height * (stride + 1):
        raise ValueError("image data short: %d of %d bytes" % (len(raw), height * (stride + 1)))
    rows, prev = [], bytes(stride)
    for y in range(height):
        start = y * (stride + 1)
        kind, line = raw[start], raw[start + 1:start + 1 + stride]
        if kind == 0:
            row = bytearray(line)
        elif kind == 1:
            row = _sub_row(line, bpp)
        elif kind == 2:
            row = _up_row(line, prev)
        elif kind == 3:
            row = _average_row(line, prev, bpp)
        elif kind == 4:
            row = _paeth_row(line, prev, bpp)
        else:
            raise ValueError("row %d has filter type %d" % (y, kind))
        rows.append(bytes(row))
        prev = row
    return width, height, rows


def screen_sample(path):
    """(distinct colours, brightness standard deviation) over a GRID x GRID sample of the PNG."""
    width, height, rows = read_png(path)
    bpp = len(rows[0]) // width if height else 0
    colours, lumas = set(), []
    for j in range(GRID):
        row = rows[(2 * j + 1) * height // (2 * GRID)]
        for i in range(GRID):
            at = (2 * i + 1) * width // (2 * GRID) * bpp
            px = row[at:at + bpp]
            rgb = (px[0], px[1], px[2]) if bpp >= 3 else (px[0],) * 3
            colours.add(rgb)
            lumas.append(0.299 * rgb[0] + 0.587 * rgb[1] + 0.114 * rgb[2])
    mean = sum(lumas) / len(lumas)
    spread = (sum((v - mean) ** 2 for v in lumas) / len(lumas)) ** 0.5
    return len(colours), spread


def read_text(folder, name):
    try:
        return (folder / name).read_text(errors="replace")
    except OSError:
        return None


def verdict(folder):
    """The check lines, the fps line and the last line; the exit code."""
    folder = Path(folder)
    log = read_text(folder, "gta2.log") or ""
    log_lines = log.splitlines()
    states = read_states(folder / "state.jsonl")
    results = []

    def check(name, why):
        results.append((name, why))

    def need(text, what=None):
        return None if text in log else "no '%s' in gta2.log" % (what or text)

    check("boot", need("[android] guest memory at 0x2000000000"))
    check("reads", need("[android] checked reads: a mapped page reads"))

    ini_text, fps_target, why = read_text(folder, "ini.txt"), None, []
    if ini_text is None:
        why.append("no ini.txt")
    else:
        ini = configparser.ConfigParser(interpolation=None, strict=False)
        try:
            ini.read_string(ini_text)
            res = ini.get("game", "res", fallback=None)
            widescreen = ini.get("game", "widescreen", fallback="0").strip()
            fps_target = ini.getint("game", "fps", fallback=30)
        except (configparser.Error, ValueError) as error:
            why.append("ini.txt does not read: %s" % str(error).splitlines()[0])
        else:
            if not res:
                why.append("ini.txt has no [game] res")
            elif not re.search(r"^\[host\] GTA2 at %s\b" % re.escape(res.strip()), log, re.M):
                why.append("no '[host] GTA2 at %s' in gta2.log" % res.strip())
            if widescreen == "1" and "[widescreen] Hor+ on" not in log:
                why.append("widescreen=1 but no '[widescreen] Hor+ on' in gta2.log")
            if fps_target > 30 and not re.search(r"^\[fps\] %d frames a second" % fps_target, log, re.M):
                why.append("fps=%d but no '[fps] %d frames a second' in gta2.log" % (fps_target, fps_target))
    check("settings", "; ".join(why) or None)

    check("frontend", None if any(map(is_frontend, states)) else "no state entry with frontend == 1")
    check("in_game", None if any(map(is_game, states)) else "no state entry with frontend == 0 and game_state == 1")

    why = [w for w in (need("[android] pad file"),) if w]
    if not re.search(r"^\[pad\] .* connected", log, re.M):
        why.append("no '[pad] ... connected' line in gta2.log")
    check("pad", "; ".join(why) or None)

    # The walk: the state entries inside the walk window (walk_states.txt) with a move held; at least
    # MIN_STEPS distinct positions among them. Spawn drift plus an unrelated held press is not a walk.
    window = (read_text(folder, "walk_states.txt") or "").split()
    if len(window) == 2 and all(w.isdigit() for w in window):
        walking = [e for e in states[int(window[0]):int(window[1])]
                   if is_game(e) and (e.get("held_actions") or 0) & 3 and e.get("ped_position_q14")]
        positions = {tuple(e["ped_position_q14"]) for e in walking}
        check("walk", None if len(positions) >= MIN_STEPS else
              "%d distinct positions among %d state entries with a held move in the walk window (at least %d)"
              % (len(positions), len(walking), MIN_STEPS))
    else:
        check("walk", "walk_states.txt is not 'A B'")

    check("keyboard", None if any(map(is_quit, states)) else "no state entry with quit_prompt == 1")

    why = []
    if "MIXER: SDL audio" not in log:
        why.append("no 'MIXER: SDL audio' in gta2.log")
    if "running silent" in log:
        why.append("gta2.log says 'running silent'")
    uid = re.search(r"\buid:(\d+)", read_text(folder, "uid.txt") or "")
    audio = read_text(folder, "audio.txt")
    if not uid:
        why.append("no uid in uid.txt")
    elif audio is None:
        why.append("no audio.txt")
    elif not any("u/pid:%s/" % uid.group(1) in line and "state:started" in line for line in audio.splitlines()):
        why.append("no player of uid %s with state:started in audio.txt" % uid.group(1))
    check("audio", "; ".join(why) or None)

    why = []
    for name in SHOTS:
        path = folder / (name + ".png")
        if not path.is_file():
            why.append("no %s.png" % name)
            continue
        try:
            colours, spread = screen_sample(path)
        except (ValueError, zlib.error, IndexError) as error:
            why.append("%s.png does not read: %s" % (name, error))
            continue
        if colours < MIN_COLOURS or spread < MIN_SPREAD:
            why.append("%s.png has %d colours and a brightness spread of %.1f on the %dx%d grid (at least %d and %.1f)"
                       % (name, colours, spread, GRID, GRID, MIN_COLOURS, MIN_SPREAD))
    check("screens", "; ".join(why) or None)

    logcat = read_text(folder, "logcat.txt")
    why = ["'%s' in gta2.log" % w for w in CRASH_LOG if w in log]
    if logcat is None:
        why.append("no logcat.txt")
    else:
        why += ["'%s' in logcat.txt" % w for w in CRASH_LOGCAT if w in logcat]
    check("no_crash", "; ".join(why) or None)

    launched, _, now = (read_text(folder, "alive.txt") or "").partition(" ")
    now = now.strip()
    if not now.isdigit():
        check("alive", "the app was gone before its stop (pidof gave '%s')" % now if (read_text(folder, "alive.txt")
              is not None) else "no alive.txt")
    elif launched.isdigit() and launched != now:
        check("alive", "pid %s at launch, %s at the end: the app restarted" % (launched, now))
    else:
        check("alive", None)

    out = ["check %s: ok" % name if why is None else "check %s: FAIL (%s)" % (name, why) for name, why in results]

    target = fps_target if fps_target is not None else "unknown"
    walk = (read_text(folder, "walk_lines.txt") or "").split()
    if len(walk) == 2 and all(w.isdigit() for w in walk):
        first, last = int(walk[0]), int(walk[1])
        flips = [int(m.group(1)) / WINDOW for n, line in enumerate(log_lines, 1) if first < n <= last
                 for m in [SCREEN_LINE.match(line)] if m]
        if flips:
            out.append("fps: %.1f drawn a second while walking (target %s)" % (sum(flips) / len(flips), target))
        else:
            out.append("fps: none, no [screen] line in log lines %d-%d (target %s)" % (first + 1, last, target))
    else:
        out.append("fps: none, walk_lines.txt is not 'A B' (target %s)" % target)

    failed = [name for name, why in results if why is not None]
    out.append("SMOKE FAIL: " + ", ".join(failed) if failed else "SMOKE PASS")
    return out, 1 if failed else 0


def main(argv):
    if len(argv) == 3 and argv[0] == "state" and argv[2] in STATE_TESTS:
        return 0 if any(map(STATE_TESTS[argv[2]], read_states(argv[1]))) else 1
    if len(argv) == 2 and argv[0] == "count":
        print(len(read_states(argv[1])))
        return 0
    if len(argv) == 2 and argv[0] == "verdict":
        lines, code = verdict(argv[1])
        print("\n".join(lines))
        return code
    print("usage: smoke_check.py state FILE frontend|game|quit | count FILE | verdict DIR", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
