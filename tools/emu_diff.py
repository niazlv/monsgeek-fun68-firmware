#!/usr/bin/env python3
"""Two builds of the keyboard firmware side by side in an emulated Cortex-M4 (Unicorn): the same console commands go to
both, and after each one the printed text, the settings and our flash pages must be the same byte for byte. The same for
random requests of the MonsGeek program. Then somebody
types: random fingers over random key settings, sensor readings in, and every report to the computer must be the same.
For changes that must not change anything: smaller code, other compiler flags, a new way to print.

    uv run --with unicorn --with pyelftools python tools/emu_diff.py OLD.elf NEW.elf [--fuzz N] [--driver N] [--scans N] [--seed S] [-v]

No keyboard needed and none touched. The hardware around the console (USB, radio, clocks, sensors) is answered by stubs:
what a command prints and stores is compared, not what the hardware does with it."""
import argparse
import multiprocessing
import os
import random
import re
import struct
import sys
import zlib

from elftools.elf.elffile import ELFFile
from unicorn import UC_ARCH_ARM, UC_HOOK_CODE, UC_MODE_MCLASS, UC_MODE_THUMB, Uc, UcError
from unicorn.arm_const import (UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3,
                               UC_ARM_REG_SP)

FLASH, RAM, STOP = 0x08000000, 0x20000000, 0x0803FFF0
LINE = 0x2001F000  # the command line: above the firmware's RAM
LIMIT = 60_000_000  # instructions a command may take

# hardware: return at once with this value (None = whatever r0 was)
STUBS = {
    "tud_cdc_n_connected": 0, "tud_cdc_n_write_flush": 0, "fw_poll": None, "tud_task_ext": None, "radio_task": None,
    "keyboard_task": None, "clock_wake_216mhz": 0, "clock_sleep_hick": 0, "leds_power": None, "leds_show": 1,
    "sensors_background": None, "sensors_scope_start": None, "sensors_scope_stop": None, "sensors_hum_busy": 0,
    "sensors_hum_start": None, "radio_set_mode": None, "radio_pair": None, "radio_host_send": 1, "tud_disconnect": 1,
    "tud_connect": 1, "guard_reset": None, "guard_enter_iap_reason": None, "sensors_frame_cycles": 12800,
    "sensors_set_timer_mhz": None, "sensors_idle": None,
}

# with the scan running: the sensors and USB answer at once, readings come from the test
SCANNING = {**{k: v for k, v in STUBS.items() if k != "keyboard_task"}, "sensors_background_on": 1, "radio_mode": 0,
            "tud_hid_n_ready": 1, "tud_mounted": 1, "tud_suspended": 0, "tud_midi_n_stream_write": 3}


class Fw:
    def __init__(self, path, stubs=STUBS):
        self.elf = ELFFile(open(path, "rb"))
        self.sym = {}
        for s in self.elf.get_section_by_name(".symtab").iter_symbols():
            if s["st_info"]["type"] in ("STT_FUNC", "STT_OBJECT"):
                self.sym.setdefault(s.name, []).append((s["st_value"], s["st_size"]))
        u = self.uc = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        u.mem_map(FLASH, 0x40000)
        u.mem_map(RAM, 0x20000)
        u.mem_map(0x40000000, 0x20000000)
        u.mem_map(0xE0000000, 0x100000)
        u.mem_write(FLASH, b"\xff" * 0x40000)
        for seg in self.elf.iter_segments():
            if seg["p_type"] == "PT_LOAD" and seg["p_filesz"]:
                u.mem_write(seg["p_paddr"], seg.data())
                if seg["p_vaddr"] != seg["p_paddr"]:
                    u.mem_write(seg["p_vaddr"], seg.data())
        self.out = bytearray()
        self.ms = 1000
        for name, ret in stubs.items():
            self.stub(name, lambda r=ret: r)
        self.stub("aircon_put", self._put)
        self.stub("fw_millis", self._millis)
        self.stub("guard_flash_erase_page", self._erase)
        self.stub("guard_flash_program_word", self._program)

    def addr(self, name, size=None):
        a = [x for x in self.sym.get(name, []) if size is None or x[1] == size]
        if len(a) != 1:
            raise KeyError(f"{name}: {len(a)} symbols")
        return a[0]

    def stub(self, name, fn):
        if name not in self.sym:
            return
        for a, _ in self.sym[name]:
            a &= ~1

            def hook(uc, *_, fn=fn):
                r = fn()
                if r is not None:
                    uc.reg_write(UC_ARM_REG_R0, r & 0xFFFFFFFF)
                uc.reg_write(UC_ARM_REG_PC, uc.reg_read(UC_ARM_REG_LR))

            self.uc.hook_add(UC_HOOK_CODE, hook, begin=a, end=a)

    def _put(self):
        self.out.append(self.uc.reg_read(UC_ARM_REG_R0) & 0xFF)

    def _millis(self):
        self.ms += 1
        return self.ms

    def _erase(self):
        a = self.uc.reg_read(UC_ARM_REG_R0)
        self.uc.mem_write(a & ~0x7FF, b"\xff" * 0x800)
        return 0

    def _program(self):
        self.uc.mem_write(self.uc.reg_read(UC_ARM_REG_R0), struct.pack("<I", self.uc.reg_read(UC_ARM_REG_R1)))
        return 0

    def call(self, name, r0=0, r1=0, r2=0):
        u = self.uc
        u.reg_write(UC_ARM_REG_SP, 0x2001E000)
        u.reg_write(UC_ARM_REG_LR, STOP | 1)
        for r, v in ((UC_ARM_REG_R0, r0), (UC_ARM_REG_R1, r1), (UC_ARM_REG_R2, r2)):
            u.reg_write(r, v)
        u.emu_start(self.addr(name)[0] | 1, STOP, count=LIMIT)
        pc = u.reg_read(UC_ARM_REG_PC)
        if pc != STOP:
            raise RuntimeError(f"{name} did not return, pc {pc:08x}")
        return u.reg_read(UC_ARM_REG_R0)

    def poke(self, name, data, size=None):
        self.uc.mem_write(self.addr(name, size)[0], data)

    def command(self, line):
        self.out = bytearray()
        self.uc.mem_write(LINE, line.encode()[:95] + b"\0")
        try:
            self.call("command", LINE)
            self.call("console_tick")
        except (UcError, RuntimeError) as e:
            pc = self.uc.reg_read(UC_ARM_REG_PC)
            self.out += f"<{e} pc {pc:08x}>".encode()
        return bytes(self.out)

    def state(self):
        a, n = self.addr("settings")
        return bytes(self.uc.mem_read(a, n)), zlib.crc32(self.uc.mem_read(0x08038000, 0x8000 - 0x10))


def boot(fw, seed):
    """the same made-up keyboard for both: factory pages, key depths, typing statistics"""
    r = random.Random(seed)
    page = bytearray(b"\xff" * 0x800)
    for i in range(126):
        struct.pack_into("<H", page, 2 * i, r.randint(2300, 2800))
    page[0x7FD:0x800] = b"\x01\x55\xaa"
    fw.uc.mem_write(0x08032000, bytes(page))
    for i in range(126):
        struct.pack_into("<H", page, 2 * i, r.randint(1300, 1700))
    fw.uc.mem_write(0x08032800, bytes(page))
    fw.uc.mem_write(0x08033000, b"\x19" * 0x100)
    for f in ("settings_load", "profiles_init", "light_init", "analog_init", "game_init", "typing_load", "adv_reset",
              "text_apply"):
        fw.call(f)
    fw.poke("akey_v_um", b"".join(struct.pack("<I", r.choice([0, 0, 30, 512, 1999, 2345, 3600])) for _ in range(68)))
    fw.poke("akey_v_speed", b"".join(struct.pack("<i", r.randint(-900, 900)) for _ in range(68)))
    fw.poke("akey_v_frac", b"".join(struct.pack("<I", r.randint(0, 65535)) for _ in range(68)))
    for _ in range(300):  # the typing statistics, through the firmware's own door
        k = r.randrange(68)
        fw.ms += r.randint(40, 400)
        fw.call("typing_key", k, r.choice([4, 5, 6, 0x2A, 0x2C, 0x1E]), 1)
        fw.call("typing_on_release", k, r.randint(500, 3600), r.randint(500, 2000))
    fw.poke("rest", b"".join(struct.pack("<i", r.randint(2000, 2900)) for _ in range(75)), 300)
    fw.poke("bat_pct", b"\x42")
    a, n = fw.addr("rt_log")
    fw.uc.mem_write(a, b"".join(struct.pack("<IBBHHxx", r.randint(0, 99999), r.randrange(68), r.randint(0, 1), r.randint(0, 3600),
                                            r.randint(0, 3600)) for _ in range(n // 12)))
    fw.poke("rt_log_n", struct.pack("<I", 90))
    for name in ("hum_s1", "hum_s2"):
        fw.poke(name, b"".join(struct.pack("<i", r.randint(-2_000_000, 2_000_000)) for _ in range(136)))


FIXED = """unlock
name|name 1 Моя клавиатура|name 2 Hello "x"|name|name 1 default|name 4 x|name 1 |name 2 toolongtoolongtoolongtoolong|name x
events|keys|cable|battery|power|latency|stats|stats json|stats save|stats reset|stats|stats json|taps on|taps|taps off|taps
cfg json|profile|profile json|profile 2|profile name 2 Игры "a\\b"|profile copy 2 3|profile json|profile reset 3|profile drop 3|profile 5|profile name 9 x|profile 1|profile name 1|profile copy 1|profile
key W|key W act 1.2|key A rt 0.2 0.3|key A rt 0.15|key S first 0.8|key D cont|key D|key F dks 3.0 LShift|key F|key F dks off|key G mouse wheelup|key G|key H midi 60|key H|key J axis lx-|key J|key J axis rt|key J|key K off|key K|key K hid|key L key|key all normal|key all default|key nope|key W act 9|key W rt 9 9|key W midi 200|key W axis zz|key W mouse zz|key W dks 0.1 A|key W dks 3.0 zz|key W bogus|key W act 1,25|key W|key|key \\|key ' act 0.10|key '
depth|depth W 1|depth W 0|depth nope|depth W
cal|cal learn on|cal learn off|cal start|cal json|cal stop|cal apply|cal json|cal clear|cal|cal bogus
demo|demo depth|demo magnet 45|demo magnet 5|demo magnet|demo scales|demo snake|demo predict|demo heat|demo off|demo bogus
predict|predict type hello wor|predict type привет как де|predict reset|predict|predict bogus|predict type the "quick\\
cheat|cheat json|cheat layout on|cheat layout switch|cheat key alt+shift|cheat clip 0.8|cheat dqd 2.75|cheat clip on|cheat tachyon 70|cheat tachyon 50|cheat back on|cheat wait 80|cheat wait 5|cheat wait 251|cheat host ru|cheat host en|cheat host zz|cheat switch|cheat probe 3|cheat probe 30|cheat probe|cheat caps|cheat stats reset|cheat words clear|cheat forget|cheat json|cheat off|cheat layout caps|cheat layout ralt|cheat bogus|cheat clip 9|cheat clip .5|cheat layout|cheat clip bogus|cheat
game|game on|game|game first 0.8|game rt 0.3|game dz 0.5|game socd deep|game socd neutral|game socd off|game socd last|game log|game reset|game off|game first 9|game bogus|game rt|game
stream on|stream off|stream|light clear|light W 255 0 300|light only all 1 2 3|light all 9 8 7|light nope 1 2 3|light off|light A|light only|field
weigh|weigh 3|weigh 0|weigh cal 264|weigh cal 100|weigh cal reset|weigh cal 0|weigh preload 32.75|weigh preload 5|weigh preload 0|weigh preload x|weigh
stockcal|remap A B|remap A 0x3A|remap A fn|remap A default|remap A zz|remap zz A|remap A|remap A 300|fnmap A F|fnmap A macro 3|fnmap A macro 15|fnmap A macro 16|fnmap A default|fnmap A fn|remap E A|remap E default|remap CapsLock 0xE0|cfg json
adv json|adv A mt B LShift 180|adv S toggle|adv S toggle Q|adv D macro 5 hold|adv D macro 12 toggle|adv D macro 3|adv F dks 0.8 2.5 A:0x01 B:4 LCtrl:127|adv F dks 0.8 2.5 A:0x55|adv json|adv A off|adv A mt|adv A mt B LShift 9999|adv A bogus|adv zz off|adv F dks 0.1 2.5 A:1|adv F dks 0.8 2.5 A|adv F dks 0.8 2.5 A:0|adv F dks 0.8 2.5 A:0x1 B:2 C:3 D:4 E:5|adv F dks 0.8 2.5 A:1Z|adv D macro 16|adv json|adv|adv A|adv S toggle zz
act A effect_next|act A fn mute|act A off|act A default|act A fn default|act A fn off|act E off|act E fn off|act zz off|act A zz|act A|act|act   Q   fn play|layout json|swap A B|swap E R|swap A A|swap A|swap zz A|swap  Up  Down|layout json|layout reset|layout json|layout|layout bogus|layout  json|layouts
safe|safe on|layout json|cfg json|safe off|os|os mac|layout json|os win|os bogus
macro|macro 0|macro 0 text Hello, World! "x"|macro 0|macro 0 repeat 300|macro json|macro 3 text ab~|macro 3 put 2 04810401|macro 3 save|macro 3|macro|macro json|macro 0 play|macro 0 clear|macro 16|macro 1 bogus|macro 99 text x|macro 3 clear|macro json|macros|macro 2 put 254 0102030405|macro 2 save
usb|usb serial off|usb|usb serial on|usb bogus|vlog
fx|fx json|fx e 5 s 100 b 200 o 3 m 1 p 2 l 5 lf 9 v 1 c1 FF0080 c2 00ff00 c3 0000Ff|fx json|fx next|fx prev|fx 12|fx 200|fx 256|fx e|fx e 300|fx m 99|fx c1 zz|fx c4 000000|fx lf 16|fx user 1 0102030405060708|fx user 9 0102030405060708|fx user 1 01|fx pic 1 fill 102030|fx pic 1 5 AABBCC|fx pic 1|fx pic 9|fx pic 1 99 AABBCC|fx pic 1 zz|fx frame|fx leds|fx stream|fx 0|fx bogus|fx e 7|fxx|fx  e  9   s 1
sim on|sim W 2500 20|sim W 0|sim nope 1 2|sim off|sim W 100|sim|sim bogus
pair 1|pair 3|pair 4|mode 2|mode dongle|air|air ping|air ping f|jiggle 1 1000|jiggle 0 5|jiggle 61 1000|rate|mode usb|mode 4|mode 1x|mode|rate|jiggle 1 1000
power perf|power eco|power|power sleep|power spin|power halt|power auto|power bogus|detach 2 eco|detach 0 eco|detach 700 eco|detach 5 zz|leds on|leds off|leds white|leds force|leds on|leds bogus
bright 40|bright 999|bright|ecoclk 8|ecoclk 216|ecoclk 9|sleepclk 216|sleepclk 8|ecohz 500|ecohz 1000|ecohz auto|ecohz 77|sleepafter 300|sleepafter 0|sleepafter 99999|sleepafter 60|sleepafter
live A,D 60|live A|live off|live A,zz|live A,B,C,D,E|live W 500|live W 0|live|live off
scope W 1000 1|scope stop|scope sum 100 2|scope W 5 1|scope W 1000 9|scope nope 100 1|scope sum|scope W|hum|scope stop
pad|pad test|pad|pad x|bogus|help|NAME|Unlock|G28|AT||events|name"""


def script():
    return [c for line in FIXED.split("\n") for c in line.split("|")]


def fuzz(rng, n):
    base = [c for c in script() if c and not c.startswith(("detach", "jiggle", "rate", "depth W 1"))]
    words = sorted({w for c in base for w in re.split(r"[ ,:]", c) if w}) + ["", " ", "0", "1", "16", "255", "256", "0x1F", "1.5", "99999"]
    for _ in range(n):
        c = rng.choice(base)
        for _ in range(rng.randint(1, 2)):
            p = c.split(" ")
            i = rng.randrange(len(p))
            how = rng.random()
            if how < 0.45 and i:
                p[i] = rng.choice(words)
            elif how < 0.6:
                p.insert(i + 1, rng.choice(words))
            elif how < 0.75 and i:
                del p[i]
            elif p[i]:
                j = rng.randrange(len(p[i]))
                p[i] = p[i][:j] + rng.choice(["", " ", "9", "z", ",", ".", "-", p[i][j] * 2]) + p[i][j + 1:]
            c = " ".join(p)
        if not c.startswith(("detach", "jiggle", "depth ")):
            yield c


def session(job):
    """one part of the script, or one piece of the fuzzing, on two freshly started keyboards"""
    old, new, seed, cmds, verbose = job
    a, b = Fw(old), Fw(new)
    boot(a, seed)
    boot(b, seed)
    log, bad, answered = [], 0, 0
    for c in cmds:
        x, y = a.command(c), b.command(c)
        a.ms = b.ms = max(a.ms, b.ms)
        answered += len(x)
        if verbose:
            log.append(f"> {c}\n{x.decode('utf-8', 'replace')}")
        sa, sb = a.state(), b.state()
        if x != y or sa != sb:
            bad += 1
            i = next((i for i in range(min(len(x), len(y))) if x[i] != y[i]), min(len(x), len(y)))
            log.append(f"DIFFERS on {c!r}: text {'same' if x == y else f'at {i}: {x[max(0, i - 30):i + 50]!r} / {y[max(0, i - 30):i + 50]!r}'},"
                       f" settings {'same' if sa[0] == sb[0] else 'differ'}, flash {'same' if sa[1] == sb[1] else 'differs'}")
            if bad >= 3:
                break
    return log, len(cmds), answered, bad


SETUPS = """key all rt 0.15|key W rt 0.1 0.3|key S act 0.4|key D cont|key A first 0.5|key F dks 3.0 LShift|key G mouse wheelup
key H midi 60|key J axis lx-|key K axis rt|key L off|key all act 1.5|game on|game socd deep|game socd neutral|game rt 0.2
adv C mt B LShift 180|adv V toggle|adv B toggle Q|adv N macro 1 hold|adv M macro 1 toggle|adv E dks 0.8 2.5 A:0x01 B:4 LCtrl:127
remap Q A|remap Z fn|remap X 0xE1|fnmap R F|fnmap T macro 1|act Y mute|act U fn mute|act I off|act O effect_next|act P vol_up
cheat layout on|cheat clip on|cheat dqd on|cheat tachyon on|cheat back on|cheat layout caps|cheat layout ralt|os mac
stream on|live W,A,S,D 200|macro 1 text Hi there""".replace("\n", "|").split("|")


def typing(job):
    """random fingers on two keyboards set up in the same random way: readings in, reports and console lines out"""
    old, new, seed, scans, _ = job
    r = random.Random(seed)
    setup = r.sample(SETUPS, r.randint(0, 9)) + (["macro 1 text Hi there", "macro 1 save"] if r.random() < 0.5 else [])
    setup += r.choice([[], [], [], ["taps on"]])
    pair = [Fw(old, SCANNING), Fw(new, SCANNING)]
    rest = [r.randint(2400, 2800) for _ in range(75)]
    frame = rest[:]
    for f in pair:
        def report(head, r_data, n=None, f=f):
            u = f.uc
            n = n or u.reg_read(UC_ARM_REG_R3) & 0xFFFF
            f.out += b"\n<" + bytes(u.reg_read(x) & 0xFF for x in head) + b" " + bytes(u.mem_read(u.reg_read(r_data), n)).hex().encode() + b">\n"
            f.reports += 1
            return 1

        def mouse(f=f):
            u = f.uc
            f.out += b"\n<mouse %x %x " % (u.reg_read(UC_ARM_REG_R2) & 255, u.reg_read(UC_ARM_REG_R3) & 255)
            f.out += bytes(u.mem_read(u.reg_read(UC_ARM_REG_SP) + i, 1)[0] for i in (0, 4, 8)).hex().encode() + b">\n"
            return 1

        def take(f=f):
            f.uc.mem_write(f.uc.reg_read(UC_ARM_REG_R0), struct.pack("<75H", *frame))
            return 1

        f.reports = 0
        f.stub("tud_hid_n_keyboard_report", lambda g=report: g((UC_ARM_REG_R0, UC_ARM_REG_R2), UC_ARM_REG_R3, 6))
        f.stub("tud_hid_n_report", lambda g=report: g((UC_ARM_REG_R0, UC_ARM_REG_R1), UC_ARM_REG_R2))
        f.stub("tud_hid_n_mouse_report", mouse)
        f.stub("sensors_take", take)
        boot(f, seed)
        f.poke("rest", b"".join(struct.pack("<i", x) for x in rest), 300)
        f.call("analog_init")
        f.call("keyboard_set_hook", f.addr("on_key")[0] | 1)
        for c in setup:
            f.command(c)
        f.out = bytearray()
    a, b = pair
    fingers = {}  # sensor -> [depth now, goal, step per scan]
    for i in range(scans):
        if r.random() < 0.08 and len(fingers) < 4:
            fingers.setdefault(r.randrange(75), [0, r.choice([300, 600, 1000, 1070]), r.choice([20, 60, 200])])
        for j, x in list(fingers.items()):
            x[0] += x[2] if x[0] < x[1] else -x[2] if x[0] > x[1] else 0
            if abs(x[0] - x[1]) < x[2]:
                x[0] = x[1]
                if x[1] == 0:
                    del fingers[j]
                elif r.random() < 0.1:
                    x[1], x[2] = r.choice([0, 0, 0, 200, 500]), r.choice([20, 60, 200])
        frame[:] = [x - r.randint(-2, 3) - (fingers[j][0] if j in fingers else 0) for j, x in enumerate(rest)]
        ms = max(a.ms, b.ms) + (i % 2 == 0)
        for f in pair:
            f.ms = ms
            f.uc.mem_write(0xE0001004, struct.pack("<I", i * 13500 & 0xFFFFFFFF))
            f.call("keyboard_task")
            if i % 2 == 0:
                for t in ("typing_task", "light_sample", "predict_task", "text_task", "macro_task", "console_tick"):
                    f.call(t, ms)
        if a.out != b.out or i == scans - 1 and a.state() != b.state():
            k = next((k for k in range(min(len(a.out), len(b.out))) if a.out[k] != b.out[k]), min(len(a.out), len(b.out)))
            return [f"DIFFERS while typing, seed {seed}, scan {i}, set up {setup}: {bytes(a.out[max(0, k - 60):k + 60])!r} / "
                    f"{bytes(b.out[max(0, k - 60):k + 60])!r}"], i, a.reports, 1
    return [f"> typing {seed} {setup}\n{a.out.decode('utf-8', 'replace')}"] if job[4] else [], scans, a.reports, 0


RY_GET = (0x84, 0x89, 0x83, 0x86, 0x91, 0x87, 0x88, 0x8A, 0x90, 0xE5, 0x8B, 0x8C)
RY_SET = (0x04, 0x11, 0x07, 0x0A, 0x10, 0x65, 0x0B, 0x0C, 0x1B, 0x1E, 0x01, 0xAC, 0x0D, 0x0E)


def driver(job):
    """the MonsGeek program: random requests of its protocol (docs/14), the answer and what it left in the flash"""
    old, new, seed, count, verbose = job
    r = random.Random(seed)
    pair, log = [Fw(old), Fw(new)], []
    for f in pair:
        boot(f, seed)
    last = None
    for i in range(count):
        how = r.random()
        if last and how < 0.25:
            q = bytearray(last)  # the same again with one byte changed: neighbours of a request that did something
            q[r.randrange(1, 64)] = r.choice([0, 1, 2, 3, 4, 0x55, 0xFF, r.randrange(256)])
        else:
            q = bytearray(64)
            q[0] = r.choice(RY_GET) if how < 0.55 else r.choice(RY_SET) if how < 0.98 else r.randrange(256)
            for j in range(1, 7):
                q[j] = r.choice([0, 0, 1, 2, 3, r.randrange(16), r.randrange(256)])
            for j in range(8, 64):
                q[j] = r.choice([0, 0, r.randrange(4, 0x40), r.randrange(256)])
        q[7] = 255 - sum(q[:7]) & 255 if r.random() < 0.97 else r.randrange(256)
        last = q
        got = []
        for f in pair:
            f.out = bytearray()
            f.ms += 5
            f.uc.mem_write(LINE, bytes(q) + bytes(q))
            f.call("ry_request", LINE, LINE + 64)
            f.call("ry_task", f.ms)
            f.call("console_tick")
            got.append((bytes(f.uc.mem_read(LINE + 64, 64)).hex(), bytes(f.out), f.state()))
        for f in pair:
            f.ms = max(x.ms for x in pair)
        if verbose:
            log.append(f"> ry {q.hex()}\n{got[0][0]}")
        if got[0] != got[1]:
            return log + [f"DIFFERS on the driver's request {q.hex()}, seed {seed}, number {i}:\n  {got[0][0]}\n  {got[1][0]}"], i, 1
    return log, count, 0


def descriptors(old, new):
    """what the keyboard tells the computer about itself: every set of parts, both speeds, both types"""
    pair, bad = [Fw(old), Fw(new)], 0
    for i in range(256):
        parts, hs, kind = i & 63, i >> 6 & 1, (2, 7)[i >> 7]
        got = []
        for f in pair:
            f.poke("usb_parts", bytes([parts]))
            f.uc.mem_write(LINE, b"\0" * 512)
            f.call("build_config", LINE, hs, kind)
            a, n = f.addr("desc_hid_consumer")
            got.append(bytes(f.uc.mem_read(LINE, 512)) + bytes(f.uc.mem_read(a, n)))
        if got[0] != got[1]:
            bad += 1
            print(f"DIFFERS: USB descriptors, parts {parts:02x}, high speed {hs}, type {kind}")
    return bad


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("old")
    ap.add_argument("new")
    ap.add_argument("--fuzz", type=int, default=0, help="this many commands with random damage on top of the script")
    ap.add_argument("--driver", type=int, default=0, help="this many random requests of the MonsGeek program's protocol")
    ap.add_argument("--scans", type=int, default=0, help="this many scans with random typing, 1500 for each random set-up")
    ap.add_argument("--seed", type=int, default=1)
    ap.add_argument("-v", action="store_true", help="print every command and its answer")
    o = ap.parse_args()
    jobs = [(o.old, o.new, o.seed, line.split("|"), o.v) for line in FIXED.split("\n")]
    for i in range(0, o.fuzz, 200):
        s = o.seed * 1000 + i
        jobs.append((o.old, o.new, s, list(fuzz(random.Random(s), min(200, o.fuzz - i))), o.v))
    n = answered = bad = 0
    bad += descriptors(o.old, o.new)
    with multiprocessing.Pool(min(8, os.cpu_count())) as pool:
        for log, cmds, chars, b in pool.imap(session, jobs):
            print("".join(x + "\n" for x in log), end="")
            n, answered, bad = n + cmds, answered + chars, bad + b
        asked = scans = reports = 0
        for log, i, b in pool.imap(driver, [(o.old, o.new, o.seed * 1000 + i, 500, o.v) for i in range(o.driver // 500)]):
            print("".join(x + "\n" for x in log), end="")
            asked, bad = asked + i, bad + b
        for log, i, sent, b in pool.imap(typing, [(o.old, o.new, o.seed * 1000 + i, 1500, o.v) for i in range(o.scans // 1500)]):
            print("".join(x + "\n" for x in log), end="")
            scans, reports, bad = scans + i, reports + sent, bad + b
    print(f"{n} commands, {answered} bytes of answers; {asked} driver requests; 256 USB descriptors; {scans} scans, {reports} reports; {bad} differences")
    sys.exit(bool(bad))


if __name__ == "__main__":
    main()
