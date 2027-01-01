#!/usr/bin/env python3
"""The rest levels after a supply step, in the emulator of emu_diff.py: made-up sensors that answer the cable and the LED
supply each a little in its own way, as the real ones do, and a few fingers.

    uv run --with unicorn --with pyelftools python tools/rest_test.py FIRMWARE.elf [MORE.elf ..]

No keyboard needed and none touched."""
import multiprocessing
import random
import struct
import sys

from unicorn.arm_const import UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_R3

import emu_diff as E

EMPTY = {(2, 12), (3, 1)} | {(4, c) for c in (3, 4, 5, 7, 8)} | {(4, 10)}


class Board:
    def __init__(self, path, seed=1):
        self.r = r = random.Random(seed)
        self.fw = f = E.Fw(path, E.SCANNING)
        self.reports = []
        f.stub("tud_hid_n_keyboard_report", self.report)
        f.stub("sensors_take", self.take)
        E.boot(f, seed)
        self.stock = [r.randint(2500, 3050) for _ in range(75)]        # the factory page
        page = bytearray(b"\xff" * 0x800)
        press = bytearray(page)
        for i, s in enumerate(self.stock):
            at = 2 * (i % 15 * 6 + i // 15 + 1)
            struct.pack_into("<H", page, at, s)
            struct.pack_into("<H", press, at, round(s * 0.616))
        for p, a in ((page, 0x08032000), (press, 0x08032800)):
            p[0x7FD:] = b"\x01\x55\xaa"
            f.uc.mem_write(a, bytes(p))
        self.true = [s * 0.82 * (1 + r.uniform(-.003, .003)) for s in self.stock]  # rest at the start
        self.own = [max(-.0045, min(.0045, r.gauss(0, .0025))) for _ in range(75)]  # its own part of a step of 11 %
        self.supply, self.down, self.group = 1.0, {}, [0] * 5
        f.poke("rest", b"".join(struct.pack("<i", round(x)) for x in self.true), 300)
        f.call("analog_init")
        f.call("analog_fix_rest", f.addr("rest", 300)[0])
        # the order of the keys is the order of the sensors, empty places left out
        self.keys = [i for i in range(75) if (i // 15, i % 15) not in EMPTY]
        if len(self.keys) != 68:
            self.keys = [g * 15 + c for g, c in zip(*(f.uc.mem_read(f.addr(n)[0], 68) for n in ("akey_tab_g", "akey_tab_c")))]
        self.run(50)

    def report(self):
        u = self.fw.uc
        self.reports.append((u.reg_read(UC_ARM_REG_R2) & 255, bytes(u.mem_read(u.reg_read(UC_ARM_REG_R3), 6))))
        return 1

    def take(self):
        step = (self.supply - 1) / 0.11
        v = [round(t * self.supply * (1 + e * step + self.group[i // 15]) * (1 - self.down.get(i, 0)) + self.r.gauss(0, 4))
             for i, (t, e) in enumerate(zip(self.true, self.own))]
        self.fw.uc.mem_write(self.fw.uc.reg_read(UC_ARM_REG_R0), struct.pack("<75H", *v))
        return 1

    def run(self, ms, look=None):
        for _ in range(ms):
            self.fw.ms += 1
            self.fw.call("keyboard_task")
            if look:
                look()

    def read(self, name, fmt, n, size=None):
        return struct.unpack(f"<{n}{fmt}", self.fw.uc.mem_read(self.fw.addr(name, size)[0], 4 * n))

    def depth(self):
        """what the lighting shows: um of every key, the average over 200 ms"""
        s = [0] * 68
        def look():
            for k, x in enumerate(self.read("akey_v_um", "I", 68)):
                s[k] += x / 200
        self.run(200, look)
        return s

    def level(self):
        """ours / factory over all keys, against the start"""
        rest = self.read("rest", "i", 75, 300)
        return sum(rest[i] / self.true[i] for i in self.keys) / 68 - 1


def cable(path):
    b = Board(path)
    before = max(b.depth())
    b.supply = 1.115
    b.run(1200)
    d = b.depth()
    return (f"cable in: deepest free key {before:.0f} um before, {max(d):.0f} after, {sum(x > 45 for x in d)} keys lit, "
            f"{len(b.reports)} reports"), max(d) < 45 and not b.reports


def battery(path):
    """on battery the scan pauses between two frames, and the rows settle apart: 1013 1010 1009 1006 1006 (01.01)"""
    b = Board(path)
    b.supply, b.group = 1.009, [.004, .001, 0, -.003, -.003]
    if "analog_rest_step" in b.fw.sym:
        b.fw.call("analog_rest_step")  # set_power() in main.c
    b.run(1200)
    d = b.depth()
    return (f"on battery: deepest free key {max(d):.0f} um, keys lit per row "
            f"{[sum(x > 45 for x, i in zip(d, b.keys) if i // 15 == g) for g in range(5)]}, {len(b.reports)} reports",
            max(d) < 45 and not b.reports)


def finger(path):
    """a finger lying on a key, 0.15 mm or so, for five seconds: it must go on showing; then let go"""
    b = Board(path)
    b.run(1200)
    k = b.keys[33]
    b.down = {k: .0075}
    b.run(5000)
    d = b.depth()[33]
    b.down = {}
    b.run(1200)
    e = max(b.depth())
    return f"a finger lying on a key for 5 s: {d:.0f} um at the end, {e:.0f} um on the deepest key after it", d > 90 and e < 45


def held(path):
    b = Board(path)
    w, lying = b.keys[17], b.keys[40]
    rest = b.read("rest", "i", 75, 300)
    b.down = {w: 0.25, lying: 0.02}  # one pressed, a finger lying on another at about half a millimetre
    b.run(100)
    n = len(b.reports)
    b.supply = 1.115
    b.run(1500)
    now = b.read("rest", "i", 75, 300)
    kept = now[w] == rest[w] and now[lying] == rest[lying] and len(b.reports) == n
    b.down = {}
    b.run(1200)
    d = b.depth()
    return (f"held through the step: {'kept' if kept else 'CHANGED'}, {len(b.reports)} reports (one down, one up), "
            f"deepest key after the release {max(d):.0f} um"), kept and len(b.reports) == 2 and max(d) < 45


def sleeps(path, n=28):
    b = Board(path)
    at = []
    for i in range(n):
        b.supply = 1.0 if i % 2 else 0.89
        b.run(620)
        at.append(b.level())
    d = b.depth()
    a, z = at[3], at[-1]  # the same supply, 24 steps apart: no walking away
    return (f"{n} LED supply steps: rest level {1e4 * a:+.2f} of 10 000 after 4, {1e4 * z:+.2f} after {n}, deepest free "
            f"key {max(d):.0f} um, {len(b.reports)} reports"), abs(z - a) < 5e-5 and max(d) < 45 and not b.reports


def typing(path):
    """every press one down and one up, whatever the supply does meanwhile"""
    b = Board(path, 7)
    want = 0
    for i in range(60):
        k = b.r.choice([b.keys[j] for j in (16, 17, 18, 19, 31, 32, 33, 34, 45, 46, 47)])
        if i % 6 == 3:
            b.supply = b.r.choice([0.89, 1.0, 1.115])
            b.run(b.r.choice([5, 40, 300]))
        for x in (.03, .1, .2, .3):
            b.down = {k: x}
            b.run(3)
        b.run(b.r.randint(10, 60))
        for x in (.2, .1, .03, 0):
            b.down = {k: x}
            b.run(3)
        b.run(b.r.randint(10, 90))
        want += 2
    return f"60 presses over 10 steps: {len(b.reports)} reports of {want}", len(b.reports) == want


def one(job):
    path, test = job
    try:
        return test(path)
    except Exception as e:
        return f"{test.__name__}: {type(e).__name__} {e}", False


if __name__ == "__main__":
    jobs = [(p, t) for p in sys.argv[1:] for t in (cable, battery, finger, held, sleeps, typing)]
    bad = 0
    with multiprocessing.Pool() as pool:
        for (p, t), (text, ok) in zip(jobs, pool.map(one, jobs, 1)):
            bad += not ok
            print("ok  " if ok else "FAIL", p.split("/")[-1] + ":", text)
    sys.exit(bool(bad))
