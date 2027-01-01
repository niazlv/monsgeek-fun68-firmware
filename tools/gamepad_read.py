"""Reads the FUN68 analog gamepad (example 08, keys with role axis) and prints the axes when they change.

  python3 -I tools/gamepad_read.py 20        # 20 s

Interface 5 of 3151:5030, TinyUSB's gamepad report: x, y, z, rz, rx, ry (int8), hat, 32 buttons.
A gamepad is not a keyboard, so macOS opens it without the "Input Monitoring" permission.
"""
import sys
import time

import hid

secs = float(sys.argv[1]) if len(sys.argv) > 1 else 15
path = next((d["path"] for d in hid.enumerate(0x3151, 0x5030) if d["usage_page"] == 1 and d["usage"] == 5), None)
if not path:
    raise SystemExit("no FUN68 gamepad (example 08 with the analog build?)")
dev = hid.device()
dev.open_path(path)
dev.set_nonblocking(True)
names = ["LX", "LY", "RX", "RY", "LT", "RT"]
last, t0, n = None, time.time(), 0
while time.time() - t0 < secs:
    r = dev.read(16)
    if not r:
        time.sleep(0.002)
        continue
    n += 1
    axes = [b - 256 if b > 127 else b for b in r[:6]]
    if axes != last:
        bar = "  ".join(f"{nm} {v:+4d}" for nm, v in zip(names, axes))
        print(f"{time.time() - t0:7.3f} s  {bar}", flush=True)
        last = axes
dev.close()
print(f"{n} reports")
