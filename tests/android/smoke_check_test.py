"""tools/android/smoke_check.py against evidence folders built here: a run
that passes, and one broken thing at a time (no game, a black screenshot,
silent audio, a crash, the wrong resolution). The PNGs are written with zlib
and struct, their rows using every filter type 0-4. Run on the Mac by
tools/android/host_tests.sh:
    python3 -I tests/android/smoke_check_test.py
"""
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import zlib

ROOT = Path(__file__).resolve().parents[2]
CHECK = ROOT / "tools/android/smoke_check.py"
SMOKE = ROOT / "tools/android/smoke.sh"
sys.path.insert(0, str(ROOT / "tools/android"))

UID = 10321
PID = 24634
INI = """[present]
scale=integer
fullscreen=1
picture=Classic
aa=off
scaler=off
[game]
res=1752x1095
widescreen=1
fps=60
mode3d=off
[sound]
mute=0
"""
LOG = [
    "[android] GTA2 stage 0, files at /data/data/io.github.gta2recomp/files",
    "[android] guest memory at 0x2000000000 (RECOMP_MEM_BASE), 4 GB reserved",
    "[android] checked reads: a mapped page reads, a reserved page does not",
    "[android] pad file /data/data/io.github.gta2recomp/files/pad.txt: virtual pad attached",
    "[widescreen] Hor+ on: wider than 4:3 shows more world at the sides",
    "[host] GTA2 at 1752x1095 (--res, or F10's Resolution for the next start)",
    "[fps] 60 frames a second, the logic at 30: extra frames blended between ticks",
    "[pad] GTA2 pad file connected: stick/dpad steer, A/cross the vehicle",
    "MIXER: SDL audio 22050 Hz 16-bit stereo, 512-frame buffers",
    "[screen] 60.1 frames shown/s (310 of them flips), longest gap 40 ms; flips held 1 of 60 Hz, 0 late",  # line 10
    "[screen] 59.8 frames shown/s (290 of them flips), longest gap 41 ms; flips held 1 of 60 Hz, 0 late",  # 11: walk
    "[screen] 60.0 frames shown/s (300 of them flips), longest gap 39 ms; flips held 1 of 60 Hz, 0 late",  # 12: walk
    "[screen] 60.0 frames shown/s (100 of them flips), longest gap 39 ms; flips held 1 of 60 Hz, 0 late",  # 13
]
WALK_STATES = "4 9\n"           # 4 state entries before the walk, 9 after: the game entries
ALIVE = "%d %d\n" % (PID, PID)
WALK_LINES = "10 12\n"          # the log had 10 lines when the walk began, 12 when it ended: lines 11 and 12


def state(frontend, game_state=None, position=None, held=None, quit_prompt=None, t=0):
    return {"kind": "state", "time_ms": t, "frontend": frontend, "game_state": game_state,
            "ped_position_q14": position, "held_actions": held, "quit_prompt": quit_prompt,
            "vehicle": 0, "world_tick_u16": t // 33}


STATES = [{"kind": "metadata", "schema": 1}] + [state(1, t=1000 * i) for i in range(4)] + [
    state(0, 1, [2613248, 2285568, 32768], 0, 0, 5000),
    state(0, 1, [2613248, 2277376, 32768], 1, 0, 6000),
    state(0, 1, [2612736, 2247680, 32768], 1, 0, 7000),
    state(0, 1, [2608640, 2247680, 32768], 1, 0, 8000),
    state(0, 1, [2608640, 2247680, 32768], 0, 1, 9000),
]


def gradient(width, height):
    """RGBA rows with many colours: red across, green down, blue mixed."""
    return [bytes(v for x in range(width) for v in (x * 255 // (width - 1), y * 255 // (height - 1),
                                                    (x * 7 + y * 13) & 255, 255)) for y in range(height)]


def uniform(width, height, rgba=(0, 0, 0, 255)):
    return [bytes(rgba) * width for _ in range(height)]


def paeth(a, b, c):
    p = a + b - c
    pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
    return a if pa <= pb and pa <= pc else b if pb <= pc else c


def write_png(path, rows, bpp=4):
    """An 8-bit RGBA PNG; row y uses filter type y % 5, so the reader meets all five."""
    width, height = len(rows[0]) // bpp, len(rows)
    out, prev = bytearray(), bytes(len(rows[0]))
    for y, row in enumerate(rows):
        kind = y % 5
        out.append(kind)
        for i, x in enumerate(row):
            a = row[i - bpp] if i >= bpp else 0
            b = prev[i]
            c = prev[i - bpp] if i >= bpp else 0
            pred = (0, a, b, (a + b) // 2, paeth(a, b, c))[kind]
            out.append((x - pred) & 255)
        prev = row

    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data) & 0xffffffff)
    ihdr = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(out)))
                           + chunk(b"IEND", b""))


def fixture(folder, log=None, states=None, logcat=None, ini=None, shots=None, alive=None):
    folder = Path(folder)
    (folder / "gta2.log").write_text("\n".join(LOG if log is None else log) + "\n")
    (folder / "state.jsonl").write_text("".join(json.dumps(e) + "\n" for e in (STATES if states is None else states)))
    (folder / "logcat.txt").write_text(logcat if logcat is not None else
                                       "12-12 23:17:33.295  %d  %d I SDL     : SDL_Main started\n" % (PID, PID))
    (folder / "audio.txt").write_text(
        "  players:\n"
        "  AudioPlaybackConfiguration piid:63 deviceIds:[2] u/pid:1000/2513 state:idle attr:AudioAttributes:\n"
        "  AudioPlaybackConfiguration piid:71 deviceIds:[2] u/pid:%d/%d state:started attr:AudioAttributes:"
        " usage=USAGE_MEDIA content=CONTENT_TYPE_UNKNOWN\n" % (UID, PID))
    (folder / "uid.txt").write_text("package:io.github.gta2recomp uid:%d\n" % UID)
    (folder / "ini.txt").write_text(INI if ini is None else ini)
    (folder / "walk_lines.txt").write_text(WALK_LINES)
    (folder / "walk_states.txt").write_text(WALK_STATES)
    (folder / "alive.txt").write_text(ALIVE if alive is None else alive)
    shots = shots or {}
    for name in ("frontend", "game", "walk", "quit"):
        write_png(folder / (name + ".png"), shots.get(name) or gradient(96, 72))
    return folder


def run(*args):
    proc = subprocess.run([sys.executable, "-I", str(CHECK), *map(str, args)], capture_output=True, text=True)
    return proc.returncode, proc.stdout.splitlines(), proc.stderr


class SmokeCheckTest(unittest.TestCase):
    def verdict(self, **kw):
        with tempfile.TemporaryDirectory() as tmp:
            return run("verdict", fixture(tmp, **kw))

    def assert_fails(self, name, **kw):
        code, lines, err = self.verdict(**kw)
        self.assertEqual(code, 1, err)
        self.assertTrue(lines[-1].startswith("SMOKE FAIL: "), lines)
        self.assertIn(name, lines[-1][len("SMOKE FAIL: "):].split(", "), lines)
        self.assertTrue(any(line.startswith("check %s: FAIL (" % name) for line in lines), lines)
        return lines

    def test_pass(self):
        code, lines, err = self.verdict()
        self.assertEqual(code, 0, "\n".join(lines) + err)
        names = ["boot", "reads", "settings", "frontend", "in_game", "pad", "walk", "keyboard", "audio", "screens",
                 "no_crash", "alive"]
        self.assertEqual(lines[:len(names)], ["check %s: ok" % n for n in names])
        # The two [screen] lines inside the walk (11 and 12): (290 + 300) / 2 / 5.
        self.assertEqual(lines[len(names)], "fps: 59.0 drawn a second while walking (target 60)")
        self.assertEqual(lines[-1], "SMOKE PASS")
        self.assertEqual(len(lines), len(names) + 2)
        # The reader gives back the pixels written, through every filter type.
        import smoke_check
        with tempfile.TemporaryDirectory() as tmp:
            rows = gradient(37, 23)
            write_png(Path(tmp) / "g.png", rows)
            width, height, pixels = smoke_check.read_png(Path(tmp) / "g.png")
            self.assertEqual((width, height), (37, 23))
            self.assertEqual(pixels, rows)

    def test_no_game(self):
        self.assert_fails("in_game", states=[e for e in STATES if e.get("frontend") != 0])

    def test_black_screen(self):
        lines = self.assert_fails("screens", shots={"walk": uniform(96, 72)})
        self.assertTrue(any("walk.png" in line for line in lines if line.startswith("check screens:")), lines)

    def test_silent(self):
        log = [line for line in LOG if not line.startswith("MIXER:")]
        self.assert_fails("audio", log=log + ["MIXER: SDL audio init failed: x -- running silent"])

    def test_crash(self):
        self.assert_fails("no_crash", logcat="12-12 23:18:01.000  %d  %d F libc    : Fatal signal 11 (SIGSEGV), "
                                             "code 1 (SEGV_MAPERR)\n" % (PID, PID))

    def test_wrong_res(self):
        self.assert_fails("settings", ini=INI.replace("res=1752x1095", "res=1168x730"))

    def test_walk_needs_held_positions(self):
        # Spawn drift (three positions, nothing held) plus one unrelated held press elsewhere.
        drift = [{"kind": "metadata", "schema": 1}] + [state(1, t=1000 * i) for i in range(4)] + [
            state(0, 1, [2613248, 2285568, 32768], 0, 0, 5000),
            state(0, 1, [2613248, 2277376, 32768], 0, 0, 6000),
            state(0, 1, [2612736, 2247680, 32768], 0, 0, 7000),
            state(0, 1, [2608640, 2247680, 32768], 1, 0, 8000),
            state(0, 1, [2608640, 2247680, 32768], 0, 1, 9000),
        ]
        lines = self.assert_fails("walk", states=drift)
        self.assertTrue(any("1 distinct positions" in line for line in lines), lines)

    def test_walk_outside_window(self):
        with tempfile.TemporaryDirectory() as tmp:
            folder = fixture(tmp)
            (folder / "walk_states.txt").write_text("8 9\n")   # the walk window holds one entry only
            code, lines, _err = run("verdict", folder)
            self.assertEqual(code, 1, lines)
            self.assertIn("walk", lines[-1])

    def test_app_gone(self):
        lines = self.assert_fails("alive", alive="%d \n" % PID)
        self.assertTrue(any("gone before its stop" in line for line in lines), lines)

    def test_app_restarted(self):
        self.assert_fails("alive", alive="%d %d\n" % (PID, PID + 1))

    def test_count_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "s.jsonl"
            path.write_text("".join(json.dumps(e) + "\n" for e in STATES) + "{torn")
            self.assertEqual(run("count", path)[1], ["9"])

    def test_state_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            playing = Path(tmp) / "playing.jsonl"
            playing.write_text("".join(json.dumps(e) + "\n" for e in STATES))
            frontend_only = Path(tmp) / "frontend.jsonl"
            frontend_only.write_text("".join(json.dumps(e) + "\n" for e in STATES if e.get("frontend") != 0))
            self.assertEqual(run("state", playing, "game")[0], 0)
            self.assertEqual(run("state", frontend_only, "game")[0], 1)
            self.assertEqual(run("state", frontend_only, "frontend")[0], 0)
            self.assertEqual(run("state", playing, "quit")[0], 0)
            self.assertEqual(run("state", frontend_only, "quit")[0], 1)

    def test_locked_device_line(self):
        # The preflight, and its exit-2 lines, moved to env.sh's tablet_preflight (stage 2), which smoke.sh calls.
        self.assertIn("tablet_preflight", SMOKE.read_text())
        text = (SMOKE.parent / "env.sh").read_text()
        self.assertIn('"SMOKE FAIL: device locked (unlock the tablet)"', text)


if __name__ == "__main__":
    unittest.main()
