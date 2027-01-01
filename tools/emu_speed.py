#!/usr/bin/env python3
"""How many instructions the busy parts of the firmware take, build against build, in the emulator of emu_diff.py: the
scan, the lighting, what every typed letter costs, the console. To see that smaller code did not become slower code.

    uv run --with unicorn --with pyelftools python tools/emu_speed.py OLD.elf NEW.elf [MORE.elf ..]

Instructions, not time: waiting for flash, for the sensors and for USB is not in it. `power` on the keyboard has the last
word (scans/s)."""
import multiprocessing
import random
import struct
import sys

from unicorn import UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_R0

import emu_diff as E

HERE = {"sensors_background_on": 1, "tud_hid_n_ready": 1, "tud_hid_n_keyboard_report": 1, "tud_hid_n_report": 1,
        "aout_scan": None, "radio_mode": 0, "tud_mounted": 1, "tud_cdc_n_connected": 1, "tud_suspended": 0}


class Fw(E.Fw):
    def __init__(self, path):
        super().__init__(path, {k: v for k, v in {**E.STUBS, **HERE}.items() if k != "keyboard_task"})
        E.boot(self, 1)
        self.call("cdcd_init")  # the real way to USB; the host takes everything at once
        a, n = self.addr("_cdcd_itf")
        m = bytes(self.uc.mem_read(a, n))
        fifo, = [a + i for i in range(4, n - 8, 2)  # struct tu_fifo: buffer, depth, .., wr_idx, rd_idx
                 if struct.unpack_from("<H", m, i)[0] == 1024 and struct.unpack_from("<I", m, i - 4)[0] >> 20 == 0x200]
        write = self.addr("tud_cdc_n_write")[0] & ~1
        self.uc.hook_add(UC_HOOK_CODE, lambda uc, *_: uc.mem_write(fifo + 6, bytes(uc.mem_read(fifo + 4, 2))),
                         begin=write, end=write)
        self.n = 0
        self.uc.hook_add(UC_HOOK_CODE, self.tick, begin=E.FLASH, end=E.FLASH + 0x3FFFF)

    def tick(self, *_):
        self.n += 1

    def cost(self, name, *args):
        self.n = 0
        self.call(name, *args)
        return self.n


def light(fw):
    r, total = random.Random(5), 0
    for e in range(1, 61, 2):
        fw.command(f"fx {e}")
        for _ in range(3):
            fw.ms += 16
            fw.call("light_press", r.randrange(68), fw.ms)
            total += fw.cost("light_render", fw.ms)
    yield "light_render, 30 effects x 3", total


def scan(fw):
    r = random.Random(7)
    rest = [r.randint(2400, 2800) for _ in range(75)]
    frame = rest[:]
    fw.poke("rest", b"".join(struct.pack("<i", x) for x in rest), 300)
    fw.call("analog_init")

    def take():
        fw.uc.mem_write(fw.uc.reg_read(UC_ARM_REG_R0), struct.pack("<75H", *frame))
        return 1

    fw.stub("sensors_take", take)
    for typing in (False, True):
        total, down = 0, -1
        for i in range(120):
            if typing and i % 20 == 0:
                down = r.randrange(75) if down < 0 else -1
            frame[:] = [x - r.randint(0, 4) - (900 if j == down else 0) for j, x in enumerate(rest)]
            fw.ms += i % 8 == 0
            total += fw.cost("keyboard_task")
        yield "keyboard_task x 120" + (", typing" if typing else ", idle"), total


def text(fw):
    for c in ("layout", "tachyon", "clip", "back"):
        fw.command(f"cheat {c} on")
    n = {"predict_key": 0, "predict_task": 0, "text_press": 0, "text_task": 0, "typing_key": 0}
    keys = {fw.call("keymap_code", k): k for k in range(67, -1, -1)}
    words = "the quick brown fox jumps over the lazy dog ghbdtn rfr ltkf "
    for ch in words:
        code = 0x2C if ch == " " else 4 + ord(ch) - 97
        n["predict_key"] += fw.cost("predict_key", code, 1)
        n["text_press"] += fw.cost("text_press", keys[code], code, 0)
        n["typing_key"] += fw.cost("typing_key", keys[code], code, 1)
        n["predict_task"] += fw.cost("predict_task")
        for _ in range(5):
            fw.ms += 20
            n["text_task"] += fw.cost("text_task", fw.ms)
        fw.call("text_release", keys[code])
        fw.call("predict_key", code, 0)
    for k, v in n.items():
        yield f"{k}, {len(words)} letters", v


def console(fw):
    for c in ("cfg json", "layout json", "stats json", "fx json", "key W", "cheat json", "bogus", "taps on",
              "light W 1 2 3"):
        fw.n = 0
        fw.command(c)
        yield "`" + c + "`", fw.n


PARTS = (light, scan, text, console)


def job(a):
    return list(PARTS[a[0]](Fw(a[1])))


def main():
    paths = sys.argv[1:]
    jobs = [(i, p) for i in range(len(PARTS)) for p in paths]
    with multiprocessing.Pool(maxtasksperchild=1) as pool:
        got = pool.map(job, jobs, 1)
    for i in range(0, len(jobs), len(paths)):
        for row in zip(*got[i:i + len(paths)]):
            print(f"{row[0][0]:32s}", *(f"{n:10d} {100 * n / row[0][1] - 100:+6.1f}%" for _, n in row))


if __name__ == "__main__":
    main()
