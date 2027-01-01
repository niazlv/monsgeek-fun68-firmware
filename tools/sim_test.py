#!/usr/bin/env python3
"""Tests with the virtual finger: the firmware replaces the sensors with scripted key depths (`sim`) and writes
every report it would send to the computer as an `R <ms> <mod> <k1..k6>` line on the console instead.
Nothing is typed into the computer, and the typing statistics and analog outputs stay quiet.

    python3 -I tools/sim_test.py            # all tests
    python3 -I tools/sim_test.py rt socd    # only the tests whose name contains one of these words
    python3 -I tools/sim_test.py --list

Runs in profile 4 (it must be empty), so the user's profiles stay as they are. Profiles 3 and 4 are emptied again
at the end, and the profile that was active before is switched back on.
Uses the USB serial console: the keyboard must be on the cable, and no other program may hold the port
(close the keytrace tab's serial connection first).
"""
import argparse
import json
import os
import select
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from serial_term import find_port, open_raw  # noqa: E402

CODES = {chr(ord("A") + i): 4 + i for i in range(26)}
CODES.update({str((i + 1) % 10): 30 + i for i in range(10)})
CODES.update({"Enter": 40, "Esc": 41, "Backspace": 42, "Tab": 43, "Space": 44})
CODES.update({f"F{i + 1}": 58 + i for i in range(12)})
CODES.update({"Right": 79, "Left": 80, "Down": 81, "Up": 82})
NAMES = {v: k for k, v in CODES.items()}
MODS = ["LCtrl", "LShift", "LAlt", "LGui", "RCtrl", "RShift", "RAlt", "RGui"]


def state(mod, keys):
    s = [MODS[i] for i in range(8) if mod >> i & 1] + [NAMES.get(c, f"0x{c:02X}") for c in keys if c]
    return "+".join(s) if s else "-"


class Kb:
    def __init__(self, port):
        self.fd = open_raw(port)
        self.buf = b""
        self.lines = []
        self.reports = []
        self.consumer = []
        self.pump(0.6)  # the greeting after the port opens
        self.cmd("unlock")  # `sim on` stops the keys typing for a while: the console wants it said

    def pump(self, seconds):
        end = time.time() + seconds
        while True:
            left = end - time.time()
            if left <= 0:
                return
            r, _, _ = select.select([self.fd], [], [], min(left, 0.02))
            if not r:
                continue
            try:
                self.buf += os.read(self.fd, 8192)
            except BlockingIOError:
                continue
            while b"\n" in self.buf:
                raw, self.buf = self.buf.split(b"\n", 1)
                s = raw.decode("utf-8", "replace").strip()
                if s.startswith("R "):
                    p = s.split()
                    self.reports.append((int(p[1]), int(p[2], 16), [int(x, 16) for x in p[3:9]]))
                elif s.startswith("C "):  # a media key (consumer usage), 0000 = released
                    self.consumer.append(s[2:].strip())
                elif s:
                    self.lines.append(s)

    def cmd(self, line, timeout=3.0):
        self.lines = []
        os.write(self.fd, (line + "\r").encode())
        end = time.time() + timeout
        while time.time() < end:
            self.pump(0.01)
            for i, s in enumerate(self.lines):
                if s.startswith("ok") or s.startswith("error"):
                    if s.startswith("error"):
                        raise RuntimeError(f"{line!r}: {s}")
                    return self.lines[: i + 1]
        raise RuntimeError(f"no answer to {line!r}: {self.lines[-3:]}")

    def json(self, line):
        return json.loads(self._json_lines(line)[0])

    def _json_lines(self, line):
        self.lines = []
        os.write(self.fd, (line + "\r").encode())
        end = time.time() + 3
        while time.time() < end:
            self.pump(0.02)
            js = [s for s in self.lines if s.startswith("{")]
            if js:
                return js
        raise RuntimeError(f"no JSON for {line!r}")

    def move(self, name, mm, ms=20):
        """the finger takes key `name` to `mm` over `ms`, then the test waits until it got there"""
        self.cmd(f"sim {name} {int(round(mm * 1000))} {ms}")
        self.pump((ms + 15) / 1000)

    def tap(self, name, mm=2.5, hold_s=0.05):
        self.move(name, mm)
        self.pump(hold_s)
        self.move(name, 0)

    def mark(self):
        return len(self.reports)

    def seq(self, since):
        """the states the computer would have seen since `since`, repeats folded"""
        out = []
        for _, mod, keys in self.reports[since:]:
            s = state(mod, keys)
            if not out or out[-1] != s:
                out.append(s)
        return out


TESTS = []


def test(fn):
    TESTS.append(fn)
    return fn


class Fail(Exception):
    pass


def expect(kb, since, want, what=""):
    got = kb.seq(since)
    if got != want:
        raise Fail(f"{what + ': ' if what else ''}expected {' | '.join(want) or 'nothing'}, got {' | '.join(got) or 'nothing'}")


# ---- the tests: each starts with all keys up, in profile 4 with the defaults ----

@test
def normal_default_point(kb):
    """the default point 2.0 mm, release 0.4 mm higher"""
    m = kb.mark()
    kb.move("A", 1.8)
    expect(kb, m, [], "1.8 mm")
    kb.move("A", 2.2)
    expect(kb, m, ["A"], "2.2 mm")
    kb.move("A", 1.7)
    expect(kb, m, ["A"], "back to 1.7 mm (release at 1.6)")
    kb.move("A", 1.5)
    expect(kb, m, ["A", "-"], "1.5 mm")


@test
def normal_own_point(kb):
    """`key A act 0.5`: presses at 0.5 mm, releases 0.4 mm higher, at 0.1 mm"""
    kb.cmd("key A act 0.5")
    m = kb.mark()
    kb.move("A", 0.45)
    expect(kb, m, [], "0.45 mm")
    kb.move("A", 0.6)
    kb.move("A", 0.15)
    expect(kb, m, ["A"], "0.6 then 0.15 mm")
    kb.move("A", 0.05)
    expect(kb, m, ["A", "-"], "0.05 mm")
    kb.cmd("key A default")


@test
def rapid_trigger(kb):
    """`key A rt 0.3 0.3`: first press at 1.0 mm, then every 0.3 mm down / up; no release in the bottom 0.4 mm"""
    kb.cmd("key A rt 0.3 0.3")
    m = kb.mark()
    kb.move("A", 0.9)
    expect(kb, m, [], "0.9 mm")
    kb.move("A", 1.2)
    expect(kb, m, ["A"], "1.2 mm")
    kb.move("A", 2.5)
    kb.move("A", 2.15)
    expect(kb, m, ["A", "-"], "up 0.35 mm from 2.5")
    kb.move("A", 2.5)
    expect(kb, m, ["A", "-", "A"], "down 0.35 mm from 2.15")
    kb.move("A", 3.6)
    kb.move("A", 3.25)
    expect(kb, m, ["A", "-", "A"], "up 0.35 mm from the bottom (bounce zone)")
    kb.move("A", 2.9)
    expect(kb, m, ["A", "-", "A", "-"], "up to 2.9 mm")
    kb.move("A", 0)
    kb.cmd("key A default")


@test
def rapid_trigger_continuous(kb):
    """`key A cont`: after a press, rapid trigger works above the first point too, until the key is back at the top"""
    kb.cmd("key A rt 0.3 0.3")
    kb.cmd("key A cont")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("A", 0.5)
    expect(kb, m, ["A", "-"], "2.0 then 0.5 mm")
    kb.move("A", 0.85)
    expect(kb, m, ["A", "-", "A"], "0.85 mm, above the first point 1.0")
    kb.move("A", 0.1)
    expect(kb, m, ["A", "-", "A", "-"], "at the top")
    kb.move("A", 0.5)
    expect(kb, m, ["A", "-", "A", "-"], "0.5 mm from the top: first point again")
    kb.move("A", 0)
    kb.cmd("key A default")


@test
def rapid_trigger_plain_stops_above_first(kb):
    """plain rapid trigger (not continuous): 0.85 mm after a release does not press"""
    kb.cmd("key A rt 0.3 0.3")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("A", 0.5)
    kb.move("A", 0.85)
    expect(kb, m, ["A", "-"], "2.0, 0.5, 0.85 mm")
    kb.move("A", 0)
    kb.cmd("key A default")


def socd(kb, mode):
    kb.cmd("game on")
    kb.cmd(f"game socd {mode}")


@test
def socd_last(kb):
    """game mode, SOCD "last": of A and D the one pressed last wins; released, the other comes back"""
    socd(kb, "last")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("D", 2.0)
    kb.move("D", 0)
    kb.move("A", 0)
    expect(kb, m, ["A", "D", "A", "-"])
    kb.cmd("game off")


@test
def socd_deep(kb):
    """SOCD "deep": the deeper of A and D wins"""
    socd(kb, "deep")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("D", 2.6)
    kb.move("A", 3.2)
    kb.move("A", 0)
    kb.move("D", 0)
    expect(kb, m, ["A", "D", "A", "D", "-"])
    kb.cmd("game off")


@test
def socd_neutral(kb):
    """SOCD "neutral": A and D together cancel out"""
    socd(kb, "neutral")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("D", 2.0)
    kb.move("D", 0)
    kb.move("A", 0)
    expect(kb, m, ["A", "-", "A", "-"])
    kb.cmd("game off")


@test
def socd_off(kb):
    """SOCD off: both go out"""
    socd(kb, "off")
    m = kb.mark()
    kb.move("A", 2.0)
    kb.move("D", 2.0)
    kb.move("A", 0)
    kb.move("D", 0)
    got = kb.seq(m)
    if got not in (["A", "A+D", "D", "-"], ["A", "D+A", "D", "-"]):
        raise Fail(f"expected A | A+D | D | -, got {' | '.join(got)}")
    kb.cmd("game off")


@test
def game_toggle_fn_g(kb):
    """Fn+G turns the game mode on: A then presses by rapid trigger at the game's first point (1.0 mm)"""
    m = kb.mark()
    kb.move("Fn", 2.5)
    kb.tap("G")
    kb.move("Fn", 0)
    expect(kb, m, [], "Fn+G sends nothing")
    m = kb.mark()
    kb.move("A", 1.2)
    expect(kb, m, ["A"], "A at 1.2 mm in the game mode")
    kb.move("A", 0)
    kb.move("Fn", 2.5)
    kb.tap("G")
    kb.move("Fn", 0)
    m = kb.mark()
    kb.move("A", 1.2)
    expect(kb, m, [], "A at 1.2 mm with the game mode off again")
    kb.move("A", 0)


@test
def mod_tap(kb):
    """Mod-Tap F: a tap is F, held longer than 200 ms it is Shift, Shift+J with J"""
    kb.cmd("adv F mt F LShift 200")
    m = kb.mark()
    kb.tap("F", hold_s=0.05)
    kb.pump(0.05)
    expect(kb, m, ["F", "-"], "tap")
    m = kb.mark()
    kb.move("F", 2.5)
    kb.pump(0.35)
    kb.move("J", 2.5)
    kb.move("J", 0)
    kb.move("F", 0)
    expect(kb, m, ["LShift", "LShift+J", "LShift", "-"], "hold, then J")
    m = kb.mark()
    kb.move("F", 2.5)
    kb.move("J", 2.5)
    kb.move("J", 0)
    kb.move("F", 0)
    got = kb.seq(m)
    if got not in (["LShift+J", "LShift", "-"], ["LShift", "LShift+J", "LShift", "-"]):
        raise Fail(f"F then J within 200 ms: expected Shift+J, got {' | '.join(got)}")
    kb.cmd("adv F off")


@test
def toggle(kb):
    """Toggle G: one press holds G down, the next lets it go"""
    kb.cmd("adv G toggle")
    m = kb.mark()
    kb.tap("G")
    kb.pump(0.05)
    expect(kb, m, ["G"], "first press")
    kb.tap("G")
    kb.pump(0.05)
    expect(kb, m, ["G", "-"], "second press")
    kb.cmd("adv G off")


@test
def dks_taps(kb):
    """DKS on H: tap H at the first point (1.0 mm), tap J at the second (3.3 mm), nothing on the way up"""
    kb.cmd("adv H dks 1.0 3.3 H:1 J:4")
    m = kb.mark()
    kb.move("H", 2.0)
    expect(kb, m, ["H", "-"], "past 1.0 mm")
    kb.move("H", 3.5)
    expect(kb, m, ["H", "-", "J", "-"], "past 3.3 mm")
    kb.move("H", 0)
    kb.pump(0.05)
    expect(kb, m, ["H", "-", "J", "-"], "back up")
    kb.cmd("adv H off")


@test
def dks_hold(kb):
    """DKS on H, held from the first point down and back up past it (mask: hold 1-2, 2-3, 3-4)"""
    kb.cmd("adv H dks 1.0 3.3 H:42")
    m = kb.mark()
    kb.move("H", 2.0)
    kb.move("H", 3.5)
    kb.move("H", 2.0)
    expect(kb, m, ["H"], "down to 3.5 and back to 2.0 mm")
    kb.move("H", 0)
    expect(kb, m, ["H", "-"], "past 1.0 mm up")
    kb.cmd("adv H off")


@test
def deep_press(kb):
    """deep press L: past 3.0 mm it sends M instead of L"""
    kb.cmd("key L dks 3.0 M")
    m = kb.mark()
    kb.move("L", 2.2)
    kb.move("L", 3.2)
    kb.move("L", 2.5)
    kb.move("L", 0)
    expect(kb, m, ["L", "M", "L", "-"])
    kb.cmd("key L default")


@test
def remap(kb):
    """`remap Q W`: Q types W"""
    kb.cmd("remap Q W")
    m = kb.mark()
    kb.tap("Q")
    expect(kb, m, ["W", "-"])
    kb.cmd("remap Q default")


@test
def fn_layer(kb):
    """Fn+1 is F1 out of the box; `fnmap J 0x3B` makes Fn+J F2; `fnmap H` takes Fn+H from the built-in macro"""
    kb.cmd("fnmap J 0x3B")
    kb.cmd("fnmap H 0x3C")
    m = kb.mark()
    kb.move("Fn", 2.5)
    kb.tap("1")
    kb.tap("J")
    kb.tap("H")
    kb.move("Fn", 0)
    expect(kb, m, ["F1", "-", "F2", "-", "F3", "-"])
    kb.cmd("fnmap J default")
    kb.cmd("fnmap H default")


@test
def key_off(kb):
    """`key Z off`: Z sends nothing"""
    kb.cmd("key Z off")
    m = kb.mark()
    kb.tap("Z")
    expect(kb, m, [])
    kb.cmd("key Z default")


@test
def six_keys(kb):
    """seven keys down: the report holds six, nothing gets stuck after"""
    names = ["Q", "W", "E", "R", "T", "Y", "U"]
    m = kb.mark()
    for n in names:
        kb.move(n, 2.5, ms=10)
    kb.pump(0.05)
    last = kb.seq(m)[-1].split("+")
    if len(last) != 6 or not set(last) <= set(names):
        raise Fail(f"seven keys: expected six of them, got {'+'.join(last)}")
    for n in names:
        kb.move(n, 0, ms=10)
    kb.pump(0.05)
    if kb.seq(m)[-1] != "-":
        raise Fail(f"after release: {kb.seq(m)[-1]}")


def key_point(kb, name):
    for s in kb.cmd(f"key {name}"):
        if "press at " in s:
            return float(s.split("press at ")[1].split()[0].rstrip(","))
    raise Fail(f"no point in the answer for {name}")


@test
def fn_tab_tune(kb):
    """Fn+Tab: K selects K, Down twice +0.2 mm, Right +0.02 mm, Esc saves; nothing is typed meanwhile"""
    before = key_point(kb, "K")
    m = kb.mark()
    kb.move("Fn", 2.5)
    kb.tap("Tab")
    kb.move("Fn", 0)
    for n in ["K", "Down", "Down", "Right", "Esc"]:
        kb.tap(n)
    kb.pump(0.1)
    expect(kb, m, [], "tuning")
    after = key_point(kb, "K")
    if abs(after - (before + 0.22)) > 0.011:
        raise Fail(f"K: {before} -> {after} mm, expected {before + 0.22:.2f}")
    m = kb.mark()
    kb.tap("K")
    expect(kb, m, ["K", "-"], "K types again after Esc")
    kb.cmd("key K default")


@test
def profiles_fn_c_v(kb):
    """Fn+C goes to profile 3, Fn+V back to 4; a setting stays in its own profile"""
    kb.cmd("key A act 0.5")
    kb.move("Fn", 2.5)
    kb.tap("C")
    kb.move("Fn", 0)
    kb.pump(0.2)
    if kb.json("profile json")["active"] != 2:
        raise Fail("Fn+C did not switch to profile 3")
    m = kb.mark()
    kb.move("A", 0.6)
    kb.move("A", 0)
    expect(kb, m, [], "profile 3: A at 0.6 mm (its own default 2.0)")
    kb.move("Fn", 2.5)
    kb.tap("V")
    kb.move("Fn", 0)
    kb.pump(0.2)
    if kb.json("profile json")["active"] != 3:
        raise Fail("Fn+V did not switch back to profile 4")
    m = kb.mark()
    kb.move("A", 0.6)
    kb.move("A", 0)
    expect(kb, m, ["A", "-"], "profile 4: A at 0.6 mm")
    kb.cmd("key A default")


def fx_frame(kb):
    """the LEDs the keyboard drew last: {led: "RRGGBB"} for the lit ones"""
    for line in kb.cmd("fx frame"):
        if line.startswith("frame "):
            f = line.split()[1]
            return {i: f[6 * i:6 * i + 6] for i in range(68) if f[6 * i:6 * i + 6] != "000000"}
    raise Fail("no frame")


@test
def light_still(kb):
    """lighting: Always On in one colour at brightness 96 is that colour scaled, on all 68 keys"""
    kb.pump(1.6)  # after a profile switch the keys show the profile number for 1.5 s, not the effect
    kb.cmd("fx e 1 m 0 c1 ff4000 b 96")
    kb.pump(0.45)  # switching effects cross-fades for 0.4 s
    f = fx_frame(kb)
    if len(f) != 68 or set(f.values()) != {"601800"}:
        raise Fail(f"expected 68 x 601800, got {len(f)} lit: {sorted(set(f.values()))[:4]}")


@test
def light_press_glow(kb):
    """lighting: "Like Shadows" lights the pressed key (A = LED 31) and nothing else"""
    kb.cmd("fx e 8 m 0 c1 00ff00 b 255")
    kb.pump(0.45)
    kb.move("A", 2.5)
    kb.move("A", 0)
    f = fx_frame(kb)
    if list(f) != [31] or not f[31].startswith("00") or f[31][2:4] < "40":
        raise Fail(f"expected LED 31 green, got {f}")


@test
def light_laser(kb):
    """lighting: Laser from G lights G's row and column"""
    kb.cmd("fx e 14 m 0 c1 ff0000 b 255")
    kb.pump(0.45)
    kb.move("G", 2.5)
    kb.move("G", 0)
    kb.pump(0.03)
    lit = set(fx_frame(kb))
    row3 = set(range(30, 44))
    column = {5, 24, 35, 52, 61}  # led_x == 6
    if not (row3 | column) <= lit:
        raise Fail(f"missing {sorted((row3 | column) - lit)}")


@test
def light_depth(kb):
    """lighting: "Depth" is as bright as the key is deep (J = LED 37)"""
    kb.cmd("fx e 32 m 0 c1 ff0000 c3 000000 b 255")
    kb.pump(0.45)
    kb.move("J", 1.8)
    kb.pump(0.08)  # the depth is an average over a frame (light.c): a frame and a bit
    half = fx_frame(kb).get(37, "000000")
    kb.move("J", 3.6)
    kb.pump(0.08)
    full = fx_frame(kb).get(37, "000000")
    kb.move("J", 0)
    if not (0x30 < int(half[:2], 16) < int(full[:2], 16) == 0xFF):
        raise Fail(f"J at 1.8 mm: {half}, at 3.6 mm: {full}")


@test
def light_per_profile(kb):
    """lighting is per profile: profile 3 starts dark, back in 4 the effect is still there"""
    kb.cmd("fx e 5 c1 0000ff")
    kb.move("Fn", 2.5)
    kb.tap("C")
    kb.move("Fn", 0)
    kb.pump(0.2)
    if kb.json("fx json")["e"] != 0:
        raise Fail("profile 3 got profile 4's light")
    kb.move("Fn", 2.5)
    kb.tap("V")
    kb.move("Fn", 0)
    kb.pump(0.2)
    if kb.json("fx json")["e"] != 5:
        raise Fail("profile 4 lost its light")


def leds(kb):
    """what went to the LEDs, indicators and all: {led: "RRGGBB"} for the lit ones"""
    for line in kb.cmd("fx leds"):
        if line.startswith("leds "):
            f = line.split()[1]
            return {i: f[6 * i:6 * i + 6] for i in range(68) if f[6 * i:6 * i + 6] != "000000"}
    raise Fail("no leds")


@test
def light_fn_map(kb):
    """Fn held: the keys of the Fn functions light up (U cable white, V the active profile 4, B battery yellow)"""
    kb.cmd("fx e 4 b 160")
    kb.pump(0.45)
    kb.move("Fn", 2.5)
    kb.pump(0.45)
    lit = leds(kb)
    kb.move("Fn", 0)
    u, v, b = lit.get(22, "000000"), lit.get(53, "000000"), lit.get(52, "000000")  # U, V, B
    if not (u[0:2] == u[2:4] == u[4:6] != "00" and int(v[4:6], 16) > int(v[0:2], 16) and b[4:6] == "00" != b[0:2]):
        raise Fail(f"U {u}, V {v}, B {b}; lit {len(lit)}")
    kb.pump(0.1)
    after = leds(kb)
    if len(after) < 60:  # the effect is back
        raise Fail(f"after Fn: {len(after)} lit")


@test
def light_fn_adjust_shows_effect(kb):
    """Fn held: the map; Fn+Up while still holding Fn: the map goes, the effect shows, 1..4 show the brightness step"""
    kb.cmd("fx e 1 m 0 c1 ff0000 b 96")
    kb.pump(0.45)
    kb.move("Fn", 2.5)
    kb.pump(0.45)
    on_map = leds(kb)
    kb.tap("Up")
    kb.pump(0.05)
    lit = leds(kb)
    kb.move("Fn", 0)
    red = [i for i, c in lit.items() if c[2:] == "0000" and c[:2] != "00"]
    meter = [lit.get(i, "000000") for i in (1, 2, 3, 4)]  # brightness 160 = step 3: keys 1..4
    if len(on_map) > 50 or len(red) < 40 or any(c[0:2] != c[2:4] or c[0:2] < "40" for c in meter):
        raise Fail(f"map {len(on_map)} lit; after Fn+Up {len(red)} red, meter {meter}")


@test
def light_force(kb):
    """"How hard": a slow press is bluer, a fast one redder"""
    kb.cmd("fx e 48 b 255")
    kb.pump(0.45)
    kb.move("Q", 2.5, ms=120)
    soft = fx_frame(kb).get(28, "000000")
    kb.move("Q", 0)
    kb.pump(0.6)
    kb.move("W", 2.5, ms=8)
    hard = fx_frame(kb).get(27, "000000")
    kb.move("W", 0)
    if not (int(soft[4:6], 16) > int(soft[0:2], 16) and int(hard[0:2], 16) > int(hard[4:6], 16)):
        raise Fail(f"soft Q {soft}, hard W {hard}")


@test
def light_hint(kb):
    """the hint over a dark keyboard: after typing "th" the likeliest next keys light up"""
    kb.cmd("fx e 0 v 1")
    kb.pump(0.45)
    kb.tap("T")
    kb.tap("H")
    kb.pump(0.1)
    lit = fx_frame(kb)
    if not lit or len(lit) > 6:
        raise Fail(f"hint: {lit}")


def fn_tap(kb, key):
    kb.move("Fn", 2.5)
    kb.tap(key)
    kb.move("Fn", 0)
    kb.pump(0.05)


@test
def light_stock_keys(kb):
    """the stock's lighting keys: Fn+Del next effect, Fn+Up brighter, Fn+] faster, Fn+\\ colour, Fn+/ variant, Fn+L off"""
    kb.cmd("fx e 1 b 96 s 96 m 0 c1 ff0000 o 0")
    fn_tap(kb, "Delete")
    j = kb.json("fx json")
    if j["e"] != 2:
        raise Fail(f"Fn+Del: effect {j['e']}, expected 2")
    fn_tap(kb, "Up")
    fn_tap(kb, "]")
    fn_tap(kb, "\\")
    j = kb.json("fx json")
    if (j["b"], j["s"], j["c"][0], j["m"]) != (160, 160, "00FF00", 0):
        raise Fail(f"Fn+Up/]/\\: bright {j['b']} speed {j['s']} colour {j['c'][0]} mode {j['m']}")
    kb.cmd("fx e 4 o 0 l 0")
    fn_tap(kb, "/")
    fn_tap(kb, "/")
    if kb.json("fx json")["o"] != 2:
        raise Fail("Fn+/ twice on Drift: expected variant 2")
    fn_tap(kb, "Right")
    j = kb.json("fx json")
    fn_tap(kb, "Left")
    fn_tap(kb, "Left")
    last = kb.json("fx json")["l"]
    if j["l"] != 1 or last != 16:
        raise Fail(f"Fn+Right: layer {j['l']}, expected 1 (glow); Fn+Left twice: {last}, expected 16 (interference, the last)")
    fn_tap(kb, "L")
    if kb.json("fx json")["off"] != 1:
        raise Fail("Fn+L did not turn the lights off")
    fn_tap(kb, "Delete")
    e = kb.json("fx json")["e"]
    fn_tap(kb, "L")
    if e != 4 or kb.json("fx json")["off"] != 0:
        raise Fail("with the lights off Fn+Del must do nothing, Fn+L again must turn them on")


@test
def light_menu(kb):
    """Fn+Enter: the lighting menu - B then 0 = full brightness, V then 3 = yellow, R then Right = a press layer,
    H then Right = the hint on; nothing is typed meanwhile; Esc closes"""
    kb.cmd("fx e 1 b 96 m 1 l 0 v 0")
    kb.pump(0.45)
    fn_tap(kb, "Enter")
    if not kb.json("fx json")["menu"]:
        raise Fail("Fn+Enter did not open the menu")
    m = kb.mark()
    for k in ["B", "0", "V", "3", "R", "Right", "H", "Right"]:
        kb.tap(k)
    kb.pump(0.1)
    lit = leds(kb)
    kb.tap("Esc")
    j = kb.json("fx json")
    typed = kb.seq(m)
    if typed:
        raise Fail(f"the menu typed {' | '.join(typed)}")
    if j["menu"] or j["b"] != 255 or j["c"][0] != "FFFF00" or j["m"] != 0 or j["l"] != 1 or not j["v"] & 1:
        raise Fail(f"after the menu: {j}")
    row = [lit.get(i, "000000") for i in range(1, 11)]  # H chosen, hint on: the number row green
    if any(c[0:2] != "00" or c[2:4] < "40" for c in row):
        raise Fail(f"number row for the hint toggle: {row}")


@test
def win_lock(kb):
    """Fn+LGui: the Windows key sends nothing until Fn+LGui again"""
    fn_tap(kb, "LGui")
    m = kb.mark()
    kb.tap("LGui")
    kb.tap("A")
    got = kb.seq(m)
    fn_tap(kb, "LGui")
    m2 = kb.mark()
    kb.tap("LGui")
    got2 = kb.seq(m2)
    if got != ["A", "-"] or got2 != ["LGui", "-"]:
        raise Fail(f"locked: {' | '.join(got)}; unlocked: {' | '.join(got2)}")


@test
def macro_on_key(kb):
    """`macro 14 text aB` bound to Delete: one press types a, Shift+B; mode hold repeats it while the key is held"""
    kb.cmd("macro 14 text aB")
    kb.cmd("adv Delete macro 14")
    m = kb.mark()
    kb.tap("Delete", hold_s=0.02)
    kb.pump(0.2)
    got = kb.seq(m)
    if got != ["A", "-", "LShift", "LShift+B", "LShift", "-"]:
        raise Fail(f"once: {' | '.join(got)}")
    kb.cmd("adv Delete macro 14 hold")
    m = kb.mark()
    kb.move("Delete", 2.5)
    kb.pump(0.35)
    kb.move("Delete", 0)
    kb.pump(0.2)
    rounds = kb.seq(m).count("A")
    if rounds < 3:
        raise Fail(f"held 0.35 s: {rounds} rounds (expected several)")


@test
def macro_on_fn(kb):
    """`fnmap K macro 14`: Fn+K plays macro 14; the key alone still types K"""
    kb.cmd("macro 14 text aB")
    kb.cmd("fnmap K macro 14")
    m = kb.mark()
    fn_tap(kb, "K")
    kb.pump(0.2)
    got = kb.seq(m)
    m2 = kb.mark()
    kb.tap("K")
    plain = kb.seq(m2)
    if got != ["A", "-", "LShift", "LShift+B", "LShift", "-"] or plain != ["K", "-"]:
        raise Fail(f"Fn+K: {' | '.join(got)}; K: {' | '.join(plain)}")


@test
def mac_mode(kb):
    """`os mac` (= Fn+O held 3 s): LGui sends Option (LAlt), LAlt sends Command (LGui), RAlt sends right Command"""
    try:
        kb.cmd("os mac")
        got = []
        for k in ["LGui", "LAlt", "RAlt"]:
            m = kb.mark()
            kb.tap(k)
            got.append(kb.seq(m))
    finally:
        kb.cmd("os win")
    m = kb.mark()
    kb.tap("LGui")
    back = kb.seq(m)
    if got != [["LAlt", "-"], ["LGui", "-"], ["RGui", "-"]] or back != ["LGui", "-"]:
        raise Fail(f"Mac: {got}; Windows again: {back}")


def hold_tap(kb, hold, key):
    kb.move(hold, 2.5)
    kb.tap(key)
    kb.move(hold, 0)
    kb.pump(0.05)


@test
def fn_moved(kb):
    """`remap CapsLock fn`: CapsLock+1 is F1; the printed Fn remapped to RGui types RGui. Fn remapped away with no other
    Fn key stays Fn (the keyboard always keeps one)"""
    kb.cmd("remap CapsLock fn")
    kb.cmd("remap Fn 0xE7")
    m = kb.mark()
    hold_tap(kb, "CapsLock", "1")
    moved = kb.seq(m)
    m = kb.mark()
    kb.tap("Fn")
    old = kb.seq(m)
    kb.cmd("remap CapsLock default")  # no Fn left anywhere: the printed one is Fn again
    m = kb.mark()
    fn_tap(kb, "1")
    guard = kb.seq(m)
    if moved != ["F1", "-"] or old != ["RGui", "-"] or guard != ["F1", "-"]:
        raise Fail(f"CapsLock+1: {moved}; old Fn: {old}; no Fn left, Fn+1: {guard}")


@test
def fn_follows_keycaps(kb):
    """keycaps moved: K and L swapped, 1 types 2 - Fn + the key that types L now turns the lights off, Fn + the key
    that types 2 is F2"""
    kb.cmd("remap K 0x0F")
    kb.cmd("remap L 0x0E")
    kb.cmd("remap 1 0x1F")
    fn_tap(kb, "K")
    off = kb.json("fx json")["off"]
    fn_tap(kb, "K")
    m = kb.mark()
    fn_tap(kb, "1")
    f = kb.seq(m)
    if off != 1 or kb.json("fx json")["off"] != 0 or f != ["F2", "-"]:
        raise Fail(f"Fn + the key typing L: off={off}; Fn + the key typing 2: {f}")


@test
def actions_move_and_off(kb):
    """the action table: next effect moved to Fn+I and taken off Fn+Delete; PageUp runs it without Fn; A switched off"""
    kb.cmd("fx e 2")
    kb.cmd("act I fn effect_next")
    kb.cmd("act Delete fn off")
    kb.cmd("act PageUp effect_next")
    kb.cmd("act A off")
    kb.pump(0.45)
    e0 = kb.json("fx json")["e"]
    fn_tap(kb, "I")
    e1 = kb.json("fx json")["e"]
    fn_tap(kb, "Delete")
    e2 = kb.json("fx json")["e"]
    m = kb.mark()
    kb.tap("PageUp")
    kb.tap("A")
    typed = kb.seq(m)
    e3 = kb.json("fx json")["e"]
    if e1 == e0 or e2 != e1 or e3 == e2 or typed:
        raise Fail(f"effect {e0} -> Fn+I {e1} -> Fn+Delete {e2} -> PageUp {e3}; typed {typed}")


@test
def actions_keep_connection(kb):
    """Bluetooth 1 moved from Fn+E to Fn+I: E can be switched off; taking it off I too brings it back on Fn+E"""
    kb.cmd("act I fn bt1")
    kb.cmd("act E fn off")
    j = {r[0]: r for r in kb.json("layout json")["keys"]}
    lines = kb.cmd("act I fn default")
    j2 = {r[0]: r for r in kb.json("layout json")["keys"]}
    if j["I"][6] != "sys:bt1" or j["E"][6] != "off" or j2["E"][6] != "sys:bt1" or "bt1 back on Fn+E" not in lines[-1]:
        raise Fail(f"I {j['I'][6]}, E {j['E'][6]}; after: E {j2['E'][6]}, answer {lines[-1]}")


@test
def swap_keycaps(kb):
    """`swap E R` (keycaps swapped): the keys trade codes and Bluetooth 1 / 2 follow the letters with no pinned
    overrides; `swap CapsLock Fn` makes CapsLock the Fn and the printed Fn type CapsLock"""
    lines = kb.cmd("swap E R")
    j = {r[0]: r for r in kb.json("layout json")["keys"]}
    kb.cmd("swap CapsLock Fn")
    j2 = {r[0]: r for r in kb.json("layout json")["keys"]}
    ok = (j["E"][1] == 0x15 and j["R"][1] == 0x08 and j["E"][6] == "sys:bt2" and j["R"][6] == "sys:bt1"
          and j["E"][4] == 0 and j["R"][4] == 0 and "note" not in lines[-1]
          and j2["CapsLock"][5] == "fn" and j2["Fn"][5] == "key:39")
    if not ok:
        raise Fail(f"E {j['E']}, R {j['R']}, answer {lines[-1]}; CapsLock {j2['CapsLock']}, Fn {j2['Fn']}")


@test
def safe_mode(kb):
    """safe mode: the printed layout - a remapped key types its own letter, a switched-off key types, Fn+Delete is the
    next effect again; `safe off` brings the saved layout back"""
    kb.cmd("remap Q 0x04")
    kb.cmd("act W off")
    kb.cmd("act Delete fn off")
    kb.cmd("fx e 2")
    kb.pump(0.45)
    try:
        kb.cmd("safe on")
        m = kb.mark()
        kb.tap("Q")
        kb.tap("W")
        typed = kb.seq(m)
        e0 = kb.json("fx json")["e"]
        fn_tap(kb, "Delete")
        e1 = kb.json("fx json")["e"]
        safe = kb.json("layout json")["safe"]
    finally:
        kb.cmd("safe off")
    m = kb.mark()
    kb.tap("Q")
    back = kb.seq(m)
    if typed != ["Q", "-", "W", "-"] or e1 == e0 or safe != 1 or back != ["A", "-"]:
        raise Fail(f"safe: typed {typed}, effect {e0}->{e1}, safe={safe}; after safe off Q types {back}")


@test
def os_per_profile(kb):
    """Windows / Mac belongs to the profile: Mac in profile 4, Windows in profile 3 - switching takes it along"""
    kb.cmd("os mac")
    kb.cmd("profile 3")
    kb.cmd("os win")
    kb.cmd("profile 4")
    in4 = kb.json("fx json")["mac"]
    kb.cmd("profile 3")
    in3 = kb.json("fx json")["mac"]
    kb.cmd("profile 4")
    kb.cmd("os win")
    if in4 != 1 or in3 != 0:
        raise Fail(f"profile 4 (Mac) -> mac={in4}; profile 3 (Windows) -> mac={in3}")


@test
def media_row(kb):
    """a Mac profile: Fn + the number row is the media row as on Apple's (Fn+1 screen darker, Fn+= louder); Fn+Esc
    switches the row to F1..F12; Windows brings F1..F12 back"""
    kb.cmd("os mac")
    c0 = len(kb.consumer)
    fn_tap(kb, "1")
    fn_tap(kb, "=")
    media = kb.consumer[c0:]
    fn_tap(kb, "Esc")
    m = kb.mark()
    fn_tap(kb, "1")
    f = kb.seq(m)
    kb.cmd("os win")
    if media != ["0070", "0000", "00E9", "0000"] or f != ["F1", "-"]:
        raise Fail(f"Mac media row: {media}; after Fn+Esc, Fn+1: {f}")


@test
def os_toggle_fn_o(kb):
    """Fn+O held 3 s on the keyboard itself: Mac -> Windows takes the number row to F1..F12, and back to media"""
    kb.cmd("os mac")
    res = []
    for _ in range(2):
        kb.move("Fn", 2.5)
        kb.pump(0.05)
        kb.move("O", 2.5)
        kb.pump(3.4)
        kb.move("O", 0)
        kb.pump(0.05)
        kb.move("Fn", 0)
        kb.pump(0.1)
        mac = kb.json("fx json")["mac"]
        m = kb.mark()
        fn_tap(kb, "1")
        res.append((mac, kb.seq(m), list(kb.consumer[-2:])))
    kb.cmd("os win")
    if res[0][0] != 0 or res[0][1] != ["F1", "-"] or res[1][0] != 1 or res[1][2] != ["0070", "0000"]:
        raise Fail(f"after Fn+O: {res}")


@test
def os_hold_shows_progress(kb):
    """Fn+O: a short tap shows the system on O and the number row (green = media); held, the row fills blue toward
    Windows; let go before 3 s - nothing changes"""
    kb.cmd("fx e 4 b 160")
    kb.cmd("os mac")
    kb.pump(0.3)
    kb.move("Fn", 2.5)
    kb.tap("O")
    kb.move("Fn", 0)
    kb.pump(0.2)
    tap = leds(kb)
    kb.move("Fn", 2.5)
    kb.pump(0.05)
    kb.move("O", 2.5)
    kb.pump(1.65)
    held = leds(kb)
    kb.move("O", 0)
    kb.pump(0.05)
    kb.move("Fn", 0)
    kb.pump(0.1)
    mac = kb.json("fx json")["mac"]
    kb.cmd("os win")
    col = lambda d, i: [int(d.get(i, "000000")[j:j + 2], 16) for j in (0, 2, 4)]
    row_tap = [col(tap, i) for i in range(1, 13)]
    o_tap = col(tap, 20)  # the LED chain snakes: the Q row runs right to left, O is 20
    lit = [col(held, i) for i in range(1, 13)]
    green = all(c[1] > 40 and c[1] > 3 * c[0] for c in row_tap)
    white_o = min(o_tap) > 40 and max(o_tap) - min(o_tap) < 16
    filled = all(c[2] > 40 and c[2] > 3 * c[0] for c in lit[:5]) and all(max(c) < 20 for c in lit[7:])
    if not (green and white_o and filled and mac == 1):
        raise Fail(f"tap: row {row_tap[:3]}.. O {o_tap}; held 1.65 s: {lit}; mac {mac}")


@test
def hint_fn_p(kb):
    """Fn+P: the hint over the running effect (it was a demo on a dark keyboard: "Fn+P switches everything off"), P
    lights blue for on; again - off"""
    kb.cmd("fx e 4 b 160")
    kb.pump(0.3)
    v0 = kb.json("fx json").get("v", 0)
    fn_tap(kb, "P")
    kb.pump(0.2)
    lit = leds(kb)
    on = kb.json("fx json")
    fn_tap(kb, "P")
    off = kb.json("fx json")
    p = lit.get(19, "000000")  # the Q row runs right to left: P is LED 19
    if not (on.get("v", 0) & 1 and not (v0 & 1) and not (off.get("v", 0) & 1) and on.get("e") == 4 and len(lit) > 50
            and int(p[4:6], 16) > int(p[0:2], 16)):
        raise Fail(f"v {v0} -> {on.get('v')} -> {off.get('v')}, effect {on.get('e')}, lit {len(lit)}, P {p}")


def macro_slots(kb):
    return {ln.split(":")[0] for ln in kb.cmd("macro") if ln.startswith("macro ") and "empty" not in ln}


@test
def macro_record_on_keyboard(kb):
    """Fn+Q, type H I, Fn+Q, press Delete: Delete now types H I; Fn+Q Fn+Q Delete (an empty recording) frees it"""
    before = macro_slots(kb)
    try:
        fn_tap(kb, "Q")
        kb.tap("H")
        kb.tap("I")
        fn_tap(kb, "Q")
        kb.tap("Delete")
        m = kb.mark()
        kb.tap("Delete", hold_s=0.02)
        kb.pump(0.4)
        got = kb.seq(m)
        fn_tap(kb, "Q")
        fn_tap(kb, "Q")
        kb.tap("Delete")
        m2 = kb.mark()
        kb.tap("Delete")
        freed = kb.seq(m2)
    finally:
        for name in macro_slots(kb) - before:
            kb.cmd(name + " clear")
    if got != ["H", "-", "I", "-"] or freed != ["0x4C", "-"]:  # 0x4C = Delete
        raise Fail(f"played: {' | '.join(got)}; after freeing: {' | '.join(freed)}")


# ---- the text modes (docs/19-cheats.md): what a computer would show ----

LAT = ["abcdefghijklmnopqrstuvwxyz1234567890", "ABCDEFGHIJKLMNOPQRSTUVWXYZ!@#$%^&*()"]
CYR = ["фисвуапршолдьтщзйкыегмцчня1234567890", 'ФИСВУАПРШОЛДЬТЩЗЙКЫЕГМЦЧНЯ!"№%:,.;()']
SIGNS = {0x2C: "    ", 0x2F: "[{хХ", 0x30: "]}ъЪ", 0x31: "\\|ёЁ", 0x33: ";:жЖ", 0x34: "'\"эЭ", 0x36: ",<бБ", 0x37: ".>юЮ",
         0x38: "/?/?", 0x2D: "-_-_", 0x2E: "=+=+"}
KEY_OF = {c: chr(65 + i) for i, c in enumerate(LAT[0][:26])} | {c: c for c in "1234567890"} | {
    c: chr(65 + i) for i, c in enumerate(CYR[0][:26])} | {" ": "Space", "х": "[", "ъ": "]", "ж": ";", "э": "'", "б": ",", "ю": "."}


def screen(kb, since, how="caps"):
    """the text the reports since `since` put on the screen of a computer in the Latin layout"""
    text, held, caps, ru = "", set(), False, False
    for _, mod, keys in kb.reports[since:]:
        for c in [k for k in keys if k and k not in held]:
            if c == 0x39:
                caps = not caps
            elif c == 0x2C and mod & 0x01:
                ru = not ru
            elif c == 0x2A:
                text = text[:-1]
            else:
                r = {"caps": caps, "ralt": bool(mod & 0x40), "switch": ru}[how]
                i = 2 * r + bool(mod & 0x22)
                text += (CYR if r else LAT)[i % 2][c - 4] if 4 <= c <= 0x27 else SIGNS.get(c, "    ")[i]
        held = set(keys)
    return text


def type_text(kb, text):
    """the keys of `text`, whatever the layout: nothing is switched"""
    for c in text:
        kb.move(KEY_OF[c], 2.5, 8)
        kb.move(KEY_OF[c], 0, 8)


def shows(kb, since, want, what="", how="caps"):
    kb.pump(0.25)
    got = screen(kb, since, how)
    if got != want:
        raise Fail(f"{what + ': ' if what else ''}expected «{want}», got «{got}»")


@test
def mode_layout(kb):
    """`cheat layout on`: Russian and English words typed in a row, no layout switched; caps, ralt and switch"""
    for how in ["caps", "ralt", "switch"]:
        kb.cmd("cheat off")
        kb.pump(0.1)
        kb.cmd(f"cheat layout {how}")
        kb.cmd("cheat layout on")
        m = kb.mark()
        type_text(kb, "привет hello world как дела ")
        shows(kb, m, "привет hello world как дела ", how, how)


@test
def mode_fix_key(kb):
    """`act Delete text_fix`: the last word in the other language, and back"""
    kb.cmd("cheat layout caps")  # `screen` reads the switch by Caps Lock; the user's own way is put back at the end
    kb.cmd("cheat layout on")
    kb.cmd("act Delete text_fix")
    m = kb.mark()
    type_text(kb, "hello ")
    shows(kb, m, "hello ")
    kb.tap("Delete")
    shows(kb, m, "руддщ ", "Delete")
    kb.tap("Delete")
    shows(kb, m, "hello ", "Delete again")


@test
def mode_off_nothing_changes(kb):
    """all modes off: the same keys send the same reports as ever, a function key of theirs does nothing"""
    kb.cmd("cheat off")
    kb.cmd("act Delete text_fix")
    m = kb.mark()
    kb.tap("Q")
    kb.tap("Delete")
    kb.move("LShift", 2.5)
    kb.tap("W")
    kb.move("LShift", 0)
    expect(kb, m, ["Q", "-", "LShift", "LShift+W", "LShift", "-"])


ENGLISH = "hello this is the weather and "  # so that the predictor knows which language the keys mean


@test
def mode_clip(kb):
    """`cheat clip on`: after "th" E counts from 0.5 mm when it moves fast; coming back up erases it; X does not"""
    kb.cmd("cheat clip on")
    kb.cmd("cheat stats reset")
    type_text(kb, ENGLISH)
    m = kb.mark()
    type_text(kb, "th")
    kb.move("E", 0.8, 4)
    kb.pump(0.03)
    shows(kb, m, "the", "0.8 mm")
    kb.move("E", 0.1, 10)
    shows(kb, m, "th", "back up")
    kb.move("E", 2.5, 12)
    kb.move("E", 0, 12)
    shows(kb, m, "the", "a full press: once")
    kb.move("X", 0.8, 4)
    kb.move("X", 0, 10)
    shows(kb, m, "the", "X at 0.8 mm")
    s = kb.json("cheat json")
    if s["early"] < 2 or s["cancelled"] < 1:
        raise Fail(f"counted {s['early']} early, {s['cancelled']} cancelled")


@test
def mode_dqd(kb):
    """`cheat dqd on`: after "th" W brushed next to E stays silent, pressed to 3.2 mm it counts"""
    kb.cmd("cheat dqd on")
    type_text(kb, ENGLISH)
    m = kb.mark()
    type_text(kb, "th")
    kb.cmd("sim E 2800 40")  # one finger on both: E a little ahead
    kb.move("W", 2.3, 40)
    kb.pump(0.05)
    kb.cmd("sim W 0 14")
    kb.move("E", 0, 12)
    shows(kb, m, "the", "brushed")
    type_text(kb, "n th")
    kb.move("E", 1.0, 5)
    kb.cmd("sim E 1400 20")
    kb.move("W", 3.2, 10)
    kb.move("W", 0, 10)
    kb.move("E", 0, 10)
    shows(kb, m, "then thw", "on purpose")


@test
def mode_tachyon(kb):
    """`cheat tachyon on`: a certain letter comes before its key; the key adds nothing, another key replaces it"""
    kb.cmd("cheat tachyon 50")
    kb.cmd("cheat tachyon on")
    type_text(kb, ENGLISH)
    kb.pump(1.0)
    m = kb.mark()
    word, ahead = "everything ", 0
    for i, c in enumerate(word):
        kb.pump(0.03)
        now = screen(kb, m)
        if now == word[: i + 1]:
            ahead += 1
        kb.move(KEY_OF[c], 2.5, 8)
        kb.move(KEY_OF[c], 0, 8)
    if ahead < 3:
        raise Fail(f"only {ahead} letters came early")
    kb.pump(0.9)  # what was typed ahead and not confirmed is gone
    shows(kb, m, word)


@test
def mode_back(kb):
    """`act Delete text_back`: the text lost with Esc is typed again"""
    kb.cmd("cheat back on")
    kb.cmd("act Delete text_back")
    kb.cmd("cheat forget")
    type_text(kb, "hello world")
    kb.tap("Esc")
    kb.pump(0.1)
    m = kb.mark()
    kb.tap("Delete")
    shows(kb, m, "hello world")
    kb.cmd("cheat forget")


def presses(kb):
    return sum(k[1] for k in kb.json("stats json")["keys"])


def restore_modes(kb, was):
    kb.cmd("cheat off")
    kb.cmd(f"cheat layout {was['how']}")
    kb.cmd(f"cheat tachyon {was['sure']}")
    for name, on in was["cheats"].items():
        if on:
            kb.cmd(f"cheat {name} on")
    kb.cmd(f"cheat host {was.get('host', 'en')}")
    kb.cmd("cheat stats reset")  # the counters show the user's typing, not the virtual finger's


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("only", nargs="*", help="run only the tests whose name contains one of these")
    ap.add_argument("--port")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    tests = [t for t in TESTS if not a.only or any(w in t.__name__ for w in a.only)]
    if a.list:
        for t in tests:
            print(f"{t.__name__:36} {t.__doc__}")
        return 0
    kb = Kb(a.port or find_port())
    prof = kb.json("profile json")
    was = prof["active"]
    if prof["profiles"][3]["used"] and was != 3:
        print("profile 4 is in use: the tests need it empty", file=sys.stderr)
        return 2
    empty3 = not prof["profiles"][2]["used"]
    stats0 = presses(kb)
    was_mac = kb.json("fx json").get("mac")  # the user's profile keeps its own Windows / Mac (it belongs to the profile)
    modes = kb.json("cheat json")  # for all profiles, the user's: switched off for the tests, put back at the end
    kb.cmd("cheat off")
    kb.cmd("profile 4")
    kb.cmd("os win")  # the tests expect Windows: set in profile 4, the user's profile is not touched
    kb.cmd("sim on")
    failed = []
    try:
        for t in tests:
            kb.cmd("profile reset 4")  # every test starts from the defaults, whatever the one before left
            t0 = time.time()
            try:
                t(kb)
                print(f"  ok    {t.__name__}  ({time.time() - t0:.1f} s)")
            except (Fail, RuntimeError) as e:
                failed.append(t.__name__)
                print(f"  FAIL  {t.__name__}: {e}")
            restore_modes(kb, dict(modes, cheats={}))
            for n in ["A", "D", "F", "G", "H", "J", "K", "L", "Q", "W", "E", "R", "T", "Y", "U", "Z", "Fn", "1",
                      "S", "X", "Space", "O", "I", "P", "N", "M", "B", "LShift",
                      "Tab", "Esc", "Down", "Right", "Left", "Up", "C", "V", "Delete", "LGui", "/"]:
                kb.cmd(f"sim {n} 0")
            kb.pump(0.05)
            locks = kb.json("fx json")  # lights off and Win lock are for all profiles: never leave them on
            if locks.get("off"):
                fn_tap(kb, "L")
            if locks.get("win"):
                fn_tap(kb, "LGui")
            if locks.get("menu"):
                kb.tap("Esc")
    finally:
        kb.cmd("safe off")

        kb.cmd("macro 14 clear")
        kb.cmd("sim off")
        restore_modes(kb, modes)
        kb.cmd(f"profile {was + 1}")
        if kb.json("fx json").get("mac") != was_mac:  # the profile brings its own; only if something went wrong
            kb.cmd("os mac" if was_mac else "os win")
        kb.cmd("profile drop 4")
        if empty3:
            kb.cmd("profile drop 3")
    stats1 = presses(kb)
    if stats1 != stats0:
        failed.append("stats_untouched")
        print(f"  FAIL  stats_untouched: key presses {stats0} -> {stats1}")
    else:
        print("  ok    stats_untouched")
    print(f"{len(tests) + 1 - len(failed)} of {len(tests) + 1} passed" + (f"; failed: {', '.join(failed)}" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
