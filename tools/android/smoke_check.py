#!/usr/bin/env python3
"""GTA2 on Android (docs/android.md): the smoke test's judge, run on the Mac.

    python3 -I tools/android/smoke_check.py state FILE frontend|game|quit
        exit 0 when an entry of the state log FILE matches: frontend means
        frontend == 1, game means frontend == 0 and game_state == 1, quit means
        quit_prompt == 1; exit 1 otherwise (no such entry, or no file yet).

    python3 -I tools/android/smoke_check.py state FILE page=N
        exit 0 when an entry has frontend == 1 and frontend_page == N (page 8 is
        the intro movie, page 0 the main menu); exit 1 otherwise.

    python3 -I tools/android/smoke_check.py movie DIR
        judges the evidence "stage1.sh movie" left in DIR: "check <name>: ok" or
        "check <name>: FAIL (<why>)" per check (decoder, aaudio, sound, picture,
        self_end, music_after, no_crash), then "MOVIE PASS" (exit 0) or
        "MOVIE FAIL: <names>" (exit 1). DIR holds gta2.log, state.jsonl,
        logcat.txt, uid.txt, movie-20.png, movie-60.png, audio-intro.txt and
        audio-menu.txt (dumpsys audio during the movie and at the menu).

    python3 -I tools/android/smoke_check.py f10 DIR
        judges the evidence "stage1.sh f10" left in DIR: "check <name>: ok" or
        "check <name>: FAIL (<why>)" per check (scale, opened, back_menu,
        back_quit, alive, no_crash), then "F10 PASS" (exit 0) or "F10 FAIL:
        <names>" (exit 1). DIR holds gta2.log, state.jsonl, logcat.txt,
        alive.txt and the shots menu0.png (the menu page before F10), f10.png
        (after F10), closed.png (after Back) and quit.png (after Back in game).

    python3 -I tools/android/smoke_check.py count FILE
        prints how many "state" entries the state log FILE holds (smoke.sh
        notes it at the start and end of the walk).

    python3 -I tools/android/smoke_check.py verdict DIR
        judges the evidence tools/android/smoke.sh left in DIR: one line per
        check, "check <name>: ok" or "check <name>: FAIL (<why>)", then the
        frames drawn a second while walking, then "SMOKE PASS" (exit 0) or
        "SMOKE FAIL: <name>, <name>" (exit 1).

DIR holds expect.txt (the renderer smoke.sh --expect asked for: software,
memory, vulkan or fallback), gta2.log, state.jsonl, logcat.txt, audio.txt (dumpsys audio during
the walk), uid.txt (cmd package list packages -U), ini.txt (the game's ini on
the tablet), walk_lines.txt ("A B": the log's line counts when the walk began
and ended), walk_states.txt ("A B": the same for the state log's entries),
alive.txt ("LAUNCH NOW": the app's pid at launch and from pidof just before
its stop; NOW empty when it was gone) and the screenshots frontend.png, game.png, walk.png and quit.png.
The walk check is tools/audit_gta2_macos.py's own movement check. Standard
library only: the PNGs are read with zlib.
"""
import configparser
import functools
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
VK_DRAWING = "[vk] drawing on"
# d3d_vulkan.c's enable, before it draws: every shader proven, the main one (d3d.frag) by a draw pipeline.
VK_SHADERS = "[vk] shaders ready: pack, unpack and keycopy kernels; clear, blit and draw pipelines"
VK_FAILED = re.compile(r"^\[vk\] .* failed \(", re.M)
SCREEN_GLES = re.compile(r"^\[screen\] .*renderer opengles2", re.M)
PRESENT_MEMORY = "[present] frames through memory"
PRESENT_VULKAN = "[present] frames stay on the GPU: Vulkan swapchain"
RENDERERS = ("software", "memory", "vulkan", "fallback")


def renderer_faults(expect, log):
    """Why gta2.log does not show the renderer smoke.sh expected (expect.txt's word); [] when it does.
    software: Direct3D in software (no Vulkan line) and SDL's GLES renderer showing the frames; memory:
    Vulkan drawing (its shaders, the draw pipeline included, ready before), frames through memory; vulkan: Vulkan drawing, frames on the GPU through a Vulkan
    swapchain; fallback: a Vulkan step failed, then the software lines."""
    if expect not in RENDERERS:
        return ["expect.txt says '%s', not one of %s" % (expect, ", ".join(RENDERERS))]
    why = []
    drawing = VK_DRAWING in log
    if expect in ("memory", "vulkan") and not drawing:
        why.append("no '%s' in gta2.log" % VK_DRAWING)
    shaders_first = VK_SHADERS in log and log.index(VK_SHADERS) < log.index(VK_DRAWING) if drawing else False
    if expect in ("memory", "vulkan") and drawing and not shaders_first:
        why.append("no '%s' before '%s' in gta2.log" % (VK_SHADERS, VK_DRAWING))
    if expect in ("software", "fallback"):
        if drawing:
            why.append("'%s' in gta2.log: Direct3D was not in software" % VK_DRAWING)
        if not SCREEN_GLES.search(log):
            why.append("no '[screen] ... renderer opengles2' in gta2.log")
    if expect == "fallback" and not VK_FAILED.search(log):
        why.append("no '[vk] ... failed (' in gta2.log")
    if expect == "memory" and PRESENT_MEMORY not in log:
        why.append("no '%s' in gta2.log" % PRESENT_MEMORY)
    if expect == "vulkan" and PRESENT_VULKAN not in log:
        why.append("no '%s' in gta2.log" % PRESENT_VULKAN)
    return why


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


def state_test(what):
    """The test of 'frontend', 'game', 'quit' or 'page=N'; None for anything else."""
    if what in STATE_TESTS:
        return STATE_TESTS[what]
    m = re.fullmatch(r"page=(\d+)", what)
    if m:
        page = int(m.group(1))
        return lambda e: is_frontend(e) and e.get("frontend_page") == page
    return None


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


@functools.lru_cache(maxsize=8)
def grid_rgb(path):
    """The GRID x GRID sample of the PNG, row by row: a list of (r, g, b)."""
    width, height, rows = read_png(path)
    bpp = len(rows[0]) // width if height else 0
    out = []   # a tuple at the end: the result is cached, so it must not be changed by a caller
    for j in range(GRID):
        row = rows[(2 * j + 1) * height // (2 * GRID)]
        for i in range(GRID):
            at = (2 * i + 1) * width // (2 * GRID) * bpp
            px = row[at:at + bpp]
            out.append((px[0], px[1], px[2]) if bpp >= 3 else (px[0],) * 3)
    return tuple(out)


def screen_sample(path):
    """(distinct colours, brightness standard deviation) over a GRID x GRID sample of the PNG."""
    colours, lumas = set(), []
    for rgb in grid_rgb(path):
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

    expect = read_text(folder, "expect.txt")
    if expect is None:
        check("renderer", "no expect.txt (smoke.sh --expect writes it)")
    else:
        check("renderer", "; ".join(renderer_faults(expect.strip(), log)) or None)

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


MOVIE_MS = (100000, 130000)   # the intro lasts 110.85 s: first page 0 minus first page 8, in the state log's ms
MIN_DIFF = 0.05               # two movie shots must differ in this share of the grid's samples
DIFF_STEP = 24                # a sample differs when its channels differ by more than this in all


def started_players(audio, uid):
    """The lines of a dumpsys audio dump that are a started player of the app's uid."""
    return [line for line in (audio or "").splitlines()
            if "u/pid:%s/" % uid in line and "state:started" in line]


def shot_problems(folder, name):
    """Why <name>.png is not a live picture by the screens rule; [] when it is."""
    path = folder / (name + ".png")
    if not path.is_file():
        return ["no %s.png" % name]
    try:
        colours, spread = screen_sample(str(path))
    except (ValueError, zlib.error, IndexError) as error:
        return ["%s.png does not read: %s" % (name, error)]
    if colours < MIN_COLOURS or spread < MIN_SPREAD:
        return ["%s.png has %d colours and a brightness spread of %.1f on the %dx%d grid (at least %d and %.1f)"
                % (name, colours, spread, GRID, GRID, MIN_COLOURS, MIN_SPREAD)]
    return []


def movie(folder):
    """The check lines and the last line of stage1.sh's movie mode; the exit code."""
    folder = Path(folder)
    log = read_text(folder, "gta2.log") or ""
    states = read_states(folder / "state.jsonl")
    results = []

    def check(name, why):
        results.append((name, why))

    def missing(*texts):
        return ["no '%s' in gta2.log" % t for t in texts if t not in log]

    def present(*texts):
        return ["'%s' in gta2.log" % t for t in texts if t in log]

    check("decoder", "; ".join(missing("[bink] 640x480, 1661 frames at 1873/125 fps, with sound",
                                       "[android] Bink movies: win32hle's bink.c on ffmpeg")
                               + present("no movie decoder")) or None)
    check("aaudio", "; ".join(missing("[dsound] AAudio, ", "MIXER: SDL audio")
                              + present("running silent", "[dsound] no audio")) or None)

    why = []
    peaks = [int(m.group(1)) for m in re.finditer(r"^\[bink\] sound: .*\bpeak (\d+)\b", log, re.M)]
    if not peaks:
        why.append("no '[bink] sound:' line with a peak in gta2.log")
    elif max(peaks) <= 0:
        why.append("the movie's sound has peak %d: silence was pushed" % max(peaks))
    uid = re.search(r"\buid:(\d+)", read_text(folder, "uid.txt") or "")
    intro = read_text(folder, "audio-intro.txt")
    if not uid:
        why.append("no uid in uid.txt")
    elif intro is None:
        why.append("no audio-intro.txt")
    else:
        n = len(started_players(intro, uid.group(1)))
        if n < 2:
            why.append("%d started player(s) of uid %s in audio-intro.txt (the mixer's and the movie's make 2)"
                       % (n, uid.group(1)))
    check("sound", "; ".join(why) or None)

    why = []
    for name in ("movie-20", "movie-60"):
        why += shot_problems(folder, name)
    if not why:
        try:
            a, b = grid_rgb(str(folder / "movie-20.png")), grid_rgb(str(folder / "movie-60.png"))
            differ = sum(1 for p, q in zip(a, b) if all(abs(x - y) > DIFF_STEP for x, y in zip(p, q)))
            if differ < MIN_DIFF * len(a):
                why.append("movie-20.png and movie-60.png differ in %d of %d samples (at least %.0f%%): a frozen picture"
                           % (differ, len(a), MIN_DIFF * 100))
        except (ValueError, zlib.error, IndexError) as error:
            why.append("the shots do not compare: %s" % error)
    check("picture", "; ".join(why) or None)

    why = []
    first8 = next((i for i, e in enumerate(states) if is_frontend(e) and e.get("frontend_page") == 8), None)
    if first8 is None:
        why.append("no state entry on page 8 (the intro)")
    else:
        first0 = next((i for i in range(first8, len(states))
                       if is_frontend(states[i]) and states[i].get("frontend_page") == 0), None)
        if first0 is None:
            why.append("page 8 never gave way to page 0: the movie did not end by itself")
        else:
            span = states[first0].get("time_ms", 0) - states[first8].get("time_ms", 0)
            if not MOVIE_MS[0] <= span <= MOVIE_MS[1]:
                why.append("page 8 lasted %.1f s, not %d-%d s" % (span / 1000, MOVIE_MS[0] // 1000, MOVIE_MS[1] // 1000))
    if re.search(r"^\[android\] pad file: seq", log, re.M):
        why.append("a pad press reached the game: the intro did not end by itself")
    check("self_end", "; ".join(why) or None)

    menu = read_text(folder, "audio-menu.txt")
    if not uid:
        check("music_after", "no uid in uid.txt")
    elif menu is None:
        check("music_after", "no audio-menu.txt")
    elif not started_players(menu, uid.group(1)):
        check("music_after", "no started player of uid %s in audio-menu.txt" % uid.group(1))
    else:
        check("music_after", None)

    logcat = read_text(folder, "logcat.txt")
    why = ["'%s' in gta2.log" % w for w in CRASH_LOG if w in log]
    if logcat is None:
        why.append("no logcat.txt")
    else:
        why += ["'%s' in logcat.txt" % w for w in CRASH_LOGCAT if w in logcat]
    check("no_crash", "; ".join(why) or None)

    out = ["check %s: ok" % name if why is None else "check %s: FAIL (%s)" % (name, why) for name, why in results]
    failed = [name for name, why in results if why is not None]
    out.append("MOVIE FAIL: " + ", ".join(failed) if failed else "MOVIE PASS")
    return out, 1 if failed else 0


SAME_SHARE = 0.99             # a shot that is the same picture as another agrees in this share of the grid's samples
MENU_LINE = re.compile(r"^\[screen\] menu at (\d+)x for (\d+(?:\.\d+)?) dpi", re.M)


def differing(a, b):
    """How many samples of two grids differ: any channel by more than DIFF_STEP."""
    return sum(1 for p, q in zip(a, b) if any(abs(x - y) > DIFF_STEP for x, y in zip(p, q)))


def round_half_up(x):
    """lroundf for x >= 0: halves away from zero."""
    return int(x + 0.5)


def f10(folder):
    """The check lines and the last line of stage1.sh's f10 mode; the exit code."""
    folder = Path(folder)
    log = read_text(folder, "gta2.log") or ""
    states = read_states(folder / "state.jsonl")
    results = []

    def check(name, why):
        results.append((name, why))

    lines = MENU_LINE.findall(log)
    if not lines:
        check("scale", "no '[screen] menu at <N>x for <D> dpi' line in gta2.log")
    else:
        why = []
        for got, dpi in lines:
            want = min(8, max(1, round_half_up(float(dpi) / 96)))
            if int(got) != want:
                why.append("menu at %sx for %s dpi, want %dx (clamp(lroundf(dpi/96), 1, 8))" % (got, dpi, want))
            elif want < 2:
                why.append("menu at %sx for %s dpi: the menu is not scaled up (at least 2x)" % (got, dpi))
        check("scale", "; ".join(why) or None)

    def grids(*names):
        out, why = [], []
        for name in names:
            path = folder / (name + ".png")
            if not path.is_file():
                why.append("no %s.png" % name)
                continue
            try:
                out.append(grid_rgb(str(path)))
            except (ValueError, zlib.error, IndexError) as error:
                why.append("%s.png does not read: %s" % (name, error))
        return out, why

    shots, why = grids("menu0", "f10")
    if not why:
        n = differing(*shots)
        if n < MIN_DIFF * len(shots[0]):
            why.append("f10.png and menu0.png differ in %d of %d samples (at least %.0f%%): F10 opened nothing"
                       % (n, len(shots[0]), MIN_DIFF * 100))
    check("opened", "; ".join(why) or None)

    shots, why = grids("closed", "menu0")
    if not why:
        n = differing(*shots)
        if n > (1 - SAME_SHARE) * len(shots[0]):
            why.append("closed.png and menu0.png differ in %d of %d samples (at most %.0f%%): Back did not close the menu"
                       % (n, len(shots[0]), (1 - SAME_SHARE) * 100))
    check("back_menu", "; ".join(why) or None)

    check("back_quit", None if any(map(is_quit, states)) else
          "no state entry with quit_prompt == 1: Back in game did not open the quit prompt")

    launched, _, now = (read_text(folder, "alive.txt") or "").partition(" ")
    now = now.strip()
    if read_text(folder, "alive.txt") is None:
        check("alive", "no alive.txt")
    elif not now.isdigit():
        check("alive", "the app was gone before its stop (pidof gave '%s'): Back left the app" % now)
    elif launched.isdigit() and launched != now:
        check("alive", "pid %s at launch, %s at the end: the app restarted" % (launched, now))
    else:
        check("alive", None)

    logcat = read_text(folder, "logcat.txt")
    why = ["'%s' in gta2.log" % w for w in CRASH_LOG if w in log]
    if logcat is None:
        why.append("no logcat.txt")
    else:
        why += ["'%s' in logcat.txt" % w for w in CRASH_LOGCAT if w in logcat]
    check("no_crash", "; ".join(why) or None)

    out = ["check %s: ok" % name if why is None else "check %s: FAIL (%s)" % (name, why) for name, why in results]
    failed = [name for name, why in results if why is not None]
    out.append("F10 FAIL: " + ", ".join(failed) if failed else "F10 PASS")
    return out, 1 if failed else 0


def main(argv):
    if len(argv) == 3 and argv[0] == "state" and state_test(argv[2]):
        return 0 if any(map(state_test(argv[2]), read_states(argv[1]))) else 1
    if len(argv) == 2 and argv[0] == "count":
        print(len(read_states(argv[1])))
        return 0
    if len(argv) == 2 and argv[0] == "verdict":
        lines, code = verdict(argv[1])
        print("\n".join(lines))
        return code
    if len(argv) == 2 and argv[0] == "f10":
        lines, code = f10(argv[1])
        print("\n".join(lines))
        return code
    if len(argv) == 2 and argv[0] == "movie":
        lines, code = movie(argv[1])
        print("\n".join(lines))
        return code
    print("usage: smoke_check.py state FILE frontend|game|quit|page=N | count FILE | verdict DIR | movie DIR | f10 DIR", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
