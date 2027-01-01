#!/usr/bin/env python3
"""From a key to the computer over the 2.4 GHz dongle, Bluetooth or the cable: the virtual finger types for real
(`sim host`), and the reports macOS gets (tools/hid_log.c) are compared with the ones the keyboard sent (its R lines).

    python3 -I tools/air_test.py                  # the dongle, all tests
    python3 -I tools/air_test.py --bt | --usb     # Bluetooth channel 2 (--bt 1..3) | the cable, to compare with
    python3 -I tools/air_test.py roll media       # only the tests whose name contains one of these words
    python3 -I tools/air_test.py --list

The keyboard stays on the cable: the commands go over its serial console. For the time of the test macOS is told to
ignore this one device's keys (hidutil, by its vendor and product number), so nothing is typed into the open window.
Volume and brightness keys do act: they are pressed in pairs, up and down. Runs in profile 4 like sim_test.py.
macOS only; needs Input Monitoring for the terminal."""
import argparse
import json
import os
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sim_test  # noqa: E402
from serial_term import find_port  # noqa: E402
from sim_test import Fail, fn_tap  # noqa: E402
from sim_test import state as named  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
PID = {"dongle": 0x5038, "bt": 0x5027, "usb": 0x5030}
TESTS = []


def test(fn):
    TESTS.append(fn)
    return fn


def state(mod, keys):
    """what is held: the places of the keys in a report mean nothing, the repeats of the dongle move them"""
    return named(mod, sorted(keys))


def now():
    return time.monotonic() * 1000


class Kb(sim_test.Kb):
    """the serial console, and when each R line came (ms, the clock of hid_log)"""

    def __init__(self, port):
        self.r_at = []
        super().__init__(port)

    def pump(self, seconds):
        end = time.time() + seconds
        while True:
            n = len(self.reports)
            left = end - time.time()
            super().pump(max(0.0, min(left, 0.0005)))
            self.r_at += [now()] * (len(self.reports) - n)
            if left <= 0:
                return

    def raw(self, text):
        os.write(self.fd, text.encode())


class Host:
    """what the computer got"""

    def __init__(self, exe, pid):
        self.keys, self.media, self.mouse, self.vendor = [], [], [], 0
        self.args = exe, pid
        self.start()

    def start(self):
        exe, pid = self.args
        self.p = subprocess.Popen([exe, hex(pid), "600"], stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
        if not self.p.stdout.readline().startswith("start"):
            raise SystemExit(f"hid_log: {self.p.stderr.read().strip()} (dongle or Bluetooth not connected?)")
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for line in self.p.stdout:
            t, what, rid, *b = line.split()
            t, b, rid = float(t), [int(x, 16) for x in b], int(rid)
            if rid and len(b) and b[0] == rid:
                b = b[1:]
            if what == "1/6" and rid <= 1 and len(b) >= 7:  # a boot keyboard (8 bytes) or Bluetooth's report 1
                k = b[2:8] if len(b) >= 8 else b[1:7]
                # the repeats of the dongle (radio.c) are no news: six times 01 is "keep the last state", then the
                # same keys in other places
                if k != [1] * 6 and (not self.keys or state(b[0], k) != state(*self.keys[-1][1:])):
                    self.keys.append((t, b[0], k))
            elif CH == "bt" and rid == 1:
                self.keys.append((t, b[0], b[1:7]))
            elif len(b) == 2:
                u = b[0] | b[1] << 8  # a release goes again over the air, for the dongle as usage 1 and 0: no news either
                if CH == "usb" or (u != 1 and (u or not self.media or self.media[-1][1])):
                    self.media.append((t, u))
            elif len(b) >= 60:
                self.vendor += 1
            else:
                self.mouse.append((t, rid, b))

    def stop(self):
        self.p.terminate()


def mute(pid, on):
    codes = [*range(0x04, 0xA5), *range(0xE0, 0xE8)] if on else []
    m = [{"HIDKeyboardModifierMappingSrc": 0x700000000 + c, "HIDKeyboardModifierMappingDst": 0x700000000} for c in codes]
    subprocess.run(["hidutil", "property", "--matching", json.dumps({"VendorID": 0x3151, "ProductID": pid}), "--set",
                    json.dumps({"UserKeyMapping": m})], check=True, stdout=subprocess.DEVNULL)


def muted(pid):
    """is every key of the device mapped to nothing? A Bluetooth keyboard that comes back is a new device for macOS,
    without the mapping: on 1.01 the tests after such a switch typed into the window in front"""
    out = subprocess.run(["hidutil", "property", "--matching", json.dumps({"VendorID": 0x3151, "ProductID": pid}),
                          "--get", "UserKeyMapping"], check=True, capture_output=True, text=True).stdout
    devices = sum(line.split()[1:2] == ["UserKeyMapping"] for line in out.splitlines())
    return devices > 0 and out.count("HIDKeyboardModifierMappingSrc") >= 160 * devices


def fold(rows):
    """(time, state) of every change"""
    out = []
    for t, m, k in rows:
        s = state(m, k)
        if not out or out[-1][1] != s:
            out.append((t, s))
    return out


def same(kb, host, r0, h0, what=""):
    """every report the keyboard sent, in order, and nothing else"""
    end = time.time() + 1.0
    while time.time() < end and len(host.keys) - h0 < len(kb.reports) - r0:
        kb.pump(0.01)
    kb.pump(0.05)
    sent = [s for _, s in fold(kb.reports[r0:])]
    got = [s for _, s in fold(host.keys[h0:])]
    if sent != got:
        i = next((i for i in range(min(len(sent), len(got))) if sent[i] != got[i]), min(len(sent), len(got)))
        raise Fail(f"{what}{len(sent)} reports sent, {len(got)} came; first difference at {i}: "
                   f"{sent[max(0, i - 1):i + 3]} -> {got[max(0, i - 1):i + 3]}")
    return len(sent)


def pct(v, p):
    v = sorted(v)
    return v[min(len(v) - 1, int(len(v) * p))]


@test
def every_key(kb, host):
    """each of the 67 keys alone: its code comes, then nothing is held"""
    r0, h0 = len(kb.reports), len(host.keys)
    names = [k[0] for k in kb.json("cfg json")["keys"] if k[0] != "Fn"]
    for n in names:
        kb.move(n, 2.5, 4)
        kb.move(n, 0, 4)
    n = same(kb, host, r0, h0)
    if n < 2 * len(names) or state(*host.keys[-1][1:]) != "-":
        raise Fail(f"{len(names)} keys, {n} reports, the last {host.keys[-1]}")
    return f"{len(names)} keys, {n} reports"


@test
def chords(kb, host):
    """modifiers with letters, six keys at once, their releases in another order"""
    r0, h0 = len(kb.reports), len(host.keys)
    for mod in ("LShift", "LCtrl", "LAlt", "RShift", "RCtrl", "RAlt", "LGui"):
        kb.move(mod, 2.5, 4)
        for k in "ASDF":
            kb.tap(k, hold_s=0.005)
        kb.move(mod, 0, 4)
    for k in "QWERTY":
        kb.move(k, 2.5, 4)
    for k in "EQTYRW":
        kb.move(k, 0, 4)
    return f"{same(kb, host, r0, h0)} reports"


@test
def roll(kb, host):
    """fast rolling typing with overlaps, ~200 presses a second for 8 s (people reach ~15): nothing lost or swapped"""
    r0, h0, t0 = len(kb.reports), len(host.keys), time.time()
    row = "QWERTYUIOPASDFGHJKLZXCVBNM"
    i = 0
    while time.time() - t0 < 8:
        kb.raw(f"sim {row[i % 26]} 2500\r")
        kb.pump(0.0025)
        kb.raw(f"sim {row[(i - 2) % 26]} 0\r")
        kb.pump(0.0025)
        i += 1
    for k in row:
        kb.cmd(f"sim {k} 0")
    n = same(kb, host, r0, h0)
    return f"{i} presses, {n} reports in {time.time() - t0:.0f} s"


@test
def switch(kb, host):
    """another radio channel worked hard just before: the first keys here must not wait for its queue"""
    other = "2" if CH == "dongle" else "dongle"
    if CH == "usb" or (CH == "bt" and link(kb, other) is None):
        return "skipped: no other channel"
    kb.cmd("remap A 0x6D")  # F18: right after the switch macOS has a new keyboard that is not muted yet
    if CH == "bt":
        mute(PID["dongle"], True)  # a keyboard of its own
        try:
            if not muted(PID["dongle"]):
                raise SystemExit("the dongle is not muted")
            for i in range(3000):
                kb.raw(f"sim {'ASDF'[i // 2 % 4]} {2500 if i % 2 == 0 else 0}\r")
                kb.pump(0.002)
            kb.pump(0.1)
        finally:
            mute(PID["dongle"], False)
    else:
        link(kb, other)
    if link(kb, BT if CH == "bt" else CH) is None:
        raise Fail("did not come back")
    r0 = len(kb.reports)
    for _ in range(10):
        kb.tap("A", hold_s=0.03)
    kb.pump(0.1)
    n = len(kb.reports) - r0
    if CH == "bt":
        kb.pump(3)
        mute(PID["bt"], True)
        host.stop()
        host.start()
    if n != 20:
        raise Fail(f"ten taps right after the switch: {n} reports of 20 left the keyboard")
    return "ten taps right after the switch, all sent"


@test
def delay(kb, host):
    """the way to the computer: when a report arrived against when its R line came over the cable (compare with --usb)"""
    r0, h0 = len(kb.reports), len(host.keys)
    for i in range(400):
        kb.raw(f"sim A {2500 if i % 2 == 0 else 0}\r")
        kb.pump(0.0071 + (i * 37 % 100) / 25000)
    same(kb, host, r0, h0)
    d = [h[0] - r for h, r in zip(host.keys[h0:], kb.r_at[r0:])]
    gaps = [b[0] - a[0] for a, b in zip(host.keys[h0:], host.keys[h0 + 1:])]
    return f"{len(d)} reports: median {pct(d, .5):+.2f} ms, 95 % {pct(d, .95):+.2f}, worst {max(d):+.2f}; shortest gap {min(gaps):.2f}"


@test
def long_hold(kb, host):
    """a key held 6 s: no release by itself, nothing repeated"""
    r0, h0 = len(kb.reports), len(host.keys)
    kb.move("J", 2.5)
    kb.pump(6)
    if len(host.keys) - h0 != 1:
        raise Fail(f"{len(host.keys) - h0} reports while J is held")
    kb.move("J", 0)
    return f"{same(kb, host, r0, h0)} reports"


@test
def busy(kb, host):
    """typing at 16..29 ms a press while a program asks over the same channel without a pause (keytrace, stats): the
    requests make holes in the dongle's link, every press and release must come all the same"""
    from fun68_hidcon import Con, open_dev
    con = Con(open_dev(CH == "bt", CH == "dongle")[0], CH == "bt", CH == "dongle")
    stop, asked, dead = threading.Event(), [], []

    def ask():
        while not stop.is_set():
            t = time.time()
            try:
                con.xfer()
                asked.append(time.time() - t)
            except SystemExit as e:
                dead.append(str(e))
    th = threading.Thread(target=ask, daemon=True)
    th.start()
    kb.pump(0.3)
    r0, h0 = len(kb.reports), len(host.keys)
    try:
        for i in range(1000):
            kb.raw(f"sim {'ASDF'[i // 2 % 4]} {2500 if i % 2 == 0 else 0}\r")
            kb.pump(0.016 + (i * 37 % 100) / 7500)
        kb.pump(0.1)
    finally:
        stop.set()
        th.join(6)
    if dead:
        raise Fail(f"{len(dead)} requests without an answer: {dead[0]}")
    n = same(kb, host, r0, h0)
    late = [h[0] - r[0] for h, r in zip(fold(host.keys[h0:]), fold([(t, m, k) for t, (_, m, k) in zip(kb.r_at[r0:], kb.reports[r0:])]))]
    return (f"{n} reports, {sum(x > 2 for x in late)} later than 2 ms, worst {max(late):.1f}; {len(asked)} requests, "
            f"median {1000 * pct(asked, .5):.0f} ms, worst {1000 * max(asked):.0f}")


@test
def caps_lock(kb, host):
    """the Caps Lock light set by the computer reaches the keyboard (text modes and the light use it)"""
    if CH == "usb":
        return "radio only"
    out = []
    for on in (1, 0, 1, 0):
        t0 = time.time()
        subprocess.run([EXE, hex(PID[CH]), "caps", str(on)], check=True, stdout=subprocess.DEVNULL)
        while True:
            line = next(s for s in kb.cmd("air") if "flags" in s)
            if bool(int(line.split("flags ")[1][:2], 16) & 2) == bool(on):
                break
            if time.time() - t0 > 2:
                raise Fail(f"set {on}: {line}")
        out.append(f"{1000 * (time.time() - t0):.0f}")
    return f"on, off, on, off: {', '.join(out)} ms"


@test
def media(kb, host):
    """volume up and down, the Mac media row: each press and release as its usage"""
    kb.cmd("os mac")
    c0, h0 = len(kb.consumer), len(host.media)
    for k in ("=", "-", "=", "-"):  # louder and quieter in pairs: the volume ends where it was
        fn_tap(kb, k)
        kb.pump(0.03)
    kb.cmd("os win")
    kb.pump(0.2)
    sent, got = [int(c, 16) for c in kb.consumer[c0:]], [u for _, u in host.media[h0:]]
    if sent != got or len(sent) != 8:
        raise Fail(f"sent {sent}, came {got}")
    return " ".join(f"{u:04X}" for u in got)


@test
def macro_text(kb, host):
    """a macro of 40 characters played by the keyboard itself: every report of the burst comes"""
    kb.cmd("macro 14 text The quick brown fox jumps over 12 lazy")
    kb.cmd("adv Delete macro 14")
    r0, h0 = len(kb.reports), len(host.keys)
    kb.tap("Delete", hold_s=0.02)
    kb.pump(1.5)
    kb.cmd("macro 14 clear")
    n = same(kb, host, r0, h0)
    if n < 60:
        raise Fail(f"only {n} reports")
    return f"{n} reports, shortest gap {min(b[0] - a[0] for a, b in zip(host.keys[h0:], host.keys[h0 + 1:])):.2f} ms"


@test
def rate(kb, host):
    """how many reports a second the link carries: the mouse one pixel back and forth, at four paces"""
    if CH == "usb":
        return "radio only (on the cable: the console's `rate`)"
    out = []
    for gap in (1000, 500, 250, 125) if CH == "dongle" else (10000, 2500):
        h0 = len(host.mouse)
        kb.lines = []
        kb.raw(f"jiggle 2 {gap}\r")
        kb.pump(2.6)
        sent = next((s for s in kb.lines if s.startswith("frames to the radio")), "?").split(":")[-1].split(" in ")[0].strip()
        t = [m for m in host.mouse[h0:]]
        if len(t) < 10:
            raise Fail(f"gap {gap} us: {sent} sent, {len(t)} came")
        dt = sorted(b[0] - a[0] for a, b in zip(t, t[1:]))
        out.append(f"every {gap} us: {sent} sent, {len(t)} came, {1000 * (len(t) - 1) / (t[-1][0] - t[0][0]):.0f}/s, median gap {pct(dt, .5):.2f} ms, longest {dt[-1]:.1f}")
    return "\n          ".join(out)


CH, EXE, BT = "dongle", "", "2"


def link(kb, ch, seconds=8.0):
    """switches the channel; the seconds until the radio says connected"""
    kb.cmd(f"mode {ch}")
    t0 = time.time()
    while ch != "usb" and time.time() - t0 < seconds:
        kb.lines = []
        kb.cmd("air")
        want = 5 if ch == "dongle" else int(ch) - 1  # the line keeps the last radio channel while on USB
        if any(f"state 3, mode {want}" in s for s in kb.lines):
            return time.time() - t0
        kb.pump(0.02)
    return 0.0 if ch == "usb" else None


def main():
    global CH, EXE, BT
    ap = argparse.ArgumentParser()
    ap.add_argument("only", nargs="*")
    ap.add_argument("--usb", action="store_true")
    ap.add_argument("--bt", nargs="?", const="2")
    ap.add_argument("--port")
    ap.add_argument("--list", action="store_true")
    a = ap.parse_args()
    tests = [t for t in TESTS if not a.only or any(w in t.__name__ for w in a.only)]
    if a.list:
        for t in tests:
            print(f"{t.__name__:12} {t.__doc__}")
        return 0
    CH, BT = "usb" if a.usb else "bt" if a.bt else "dongle", a.bt
    exe = EXE = os.path.join(tempfile.mkdtemp(prefix="hid_log"), "hid_log")
    subprocess.run(["clang", "-O2", "-o", exe, os.path.join(HERE, "hid_log.c"), "-framework", "IOKit", "-framework",
                    "CoreFoundation"], check=True)
    kb = Kb(a.port or find_port())
    prof = kb.json("profile json")
    if prof["profiles"][3]["used"] and prof["active"] != 3:
        raise SystemExit("profile 4 is in use: the tests need it empty")
    modes, failed, host = kb.json("cheat json"), [], None
    try:
        s = link(kb, a.bt or CH)
        if s is None:
            raise SystemExit("the radio did not connect")
        kb.pump(3 if CH == "bt" else 0.5)  # macOS makes the Bluetooth keyboard a device a little later
        host = Host(exe, PID[CH])
        mute(PID[CH], True)
        kb.cmd("cheat off")
        kb.cmd("profile 4")
        print(f"{CH}: connected in {s:.2f} s")
        for t in tests:
            kb.cmd("sim off")
            if not muted(PID[CH]):
                raise SystemExit("the keyboard is not muted, the tests would type into the window in front")
            kb.cmd("profile reset 4")
            kb.cmd("os win")
            kb.cmd("sim host")
            kb.pump(0.05)
            try:
                print(f"  ok    {t.__name__}: {t(kb, host)}", flush=True)
            except (Fail, RuntimeError) as e:
                failed.append(t.__name__)
                print(f"  FAIL  {t.__name__}: {e}", flush=True)
    finally:
        kb.lines = []
        for c in ("sim off", "macro 14 clear", f"profile {prof['active'] + 1}", "profile drop 4"):
            kb.cmd(c)
        sim_test.restore_modes(kb, modes)
        kb.pump(0.2)
        mute(PID[CH], False)
        kb.cmd("mode usb")
        if host:
            host.stop()
        os.remove(exe)
        os.rmdir(os.path.dirname(exe))
    print(f"{len(tests) - len(failed)} of {len(tests)} passed" + (f"; failed: {', '.join(failed)}" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
