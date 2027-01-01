"""Power bench for the FUN68 on our example 08: how much each power profile draws (macOS, stdlib only).

  python3 -I tools/power_bench.py                       # all configs, ~2 min each, table + CSV in backups/
  python3 -I tools/power_bench.py --windows 3           # more 1-minute windows per config (less noise)
  python3 -I tools/power_bench.py --only perf,eco       # a subset, in this order
  python3 -I tools/power_bench.py --only perf-white96,perf-white255,eco-white96,perf-bt,eco-bt2,perf-again
  python3 -I tools/power_bench.py --only nousb-perf,nousb-eco,nousb-sleep,nousb-halt,nousb-eco-bt,nousb-perf-bt

What it measures: the keyboard is the only device on the Mac's USB, and macOS keeps per-port power telemetry in
AppleSmartBattery -> PowerOutDetails: AccumulatedPower (mW summed once per second) and AccumulatorCount, updated
about once a minute. One window = the difference between two updates = mean power over ~60 s. The first update
after a switch is thrown away (it mixes the old and the new config).

Charging spoils the numbers: run it with the battery full (console `battery`: PC14 1 = not charging, measured
30.12: PC14 0 drew 152 mA, PC14 1 drew 76-93 mA). The script records PC14 for every window and repeats the
"perf" config at the end to show drift.

Every config is set over the console of example 08 (`power`, `leds`, `mode`), so nobody has to touch the
keyboard; "halt" stops scanning (keys dead) and returns by itself after 3 min, the script restores `power auto`,
`leds on`, `mode usb` at the end.
"""
import argparse
import csv
import datetime
import os
import re
import select
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from serial_term import find_port, open_raw  # noqa: E402

CONFIGS = [
    # name, console commands, what it shows
    ("perf", ["mode usb", "leds on", "power perf"], "performance: back-to-back scans, LEDs on (mode key lit)"),
    ("eco", ["power eco"], "economy: 1 kHz scans, WFI, LEDs on"),
    ("perf-ledoff", ["leds off", "power perf"], "performance, LED supply off"),
    ("eco-ledoff", ["power eco"], "economy, LED supply off"),
    ("sleep", ["leds on", "power sleep"], "sleep: LEDs off, 50 Hz scans, WFI"),
    ("halt", ["power halt"], "floor: no scanning, LEDs off, WFI (radio off: USB mode)"),
    ("spin", ["power spin"], "core busy, no scanning, LEDs off (CPU share vs halt)"),
    ("eco-bt", ["power eco", "mode 2"], "economy + Bluetooth 2 connected (radio on)"),
    ("perf-again", ["mode usb", "power perf"], "performance again: drift check"),
    # round 2 (--only ...): what the backlight costs, and performance vs economy on Bluetooth
    ("perf-white96", ["mode usb", "leds white", "bright 96", "power perf"], "performance, whole keyboard white, brightness 96"),
    ("perf-white255", ["bright 255"], "performance, whole keyboard white, brightness 255 (stock envelope caps it)"),
    ("eco-white96", ["bright 96", "power eco"], "economy, whole keyboard white, brightness 96"),
    ("perf-bt", ["leds on", "power perf", "mode 2"], "performance + Bluetooth 2 connected"),
    ("eco-bt2", ["power eco"], "economy + Bluetooth 2 connected (repeat)"),
    # off the USB bus (pull-up off, PHY down), still powered by the cable: close to running on the battery.
    # "detach" configs hand the keyboard a timer and give the port back; it rejoins by itself.
    ("nousb-perf", ["mode usb", "leds on", "detach 200 perf"], "no USB: performance, LEDs on (mode key)"),
    ("nousb-eco", ["detach 200 eco"], "no USB: economy, LEDs on (mode key)"),
    ("nousb-sleep", ["detach 200 sleep"], "no USB: sleep (LEDs off, 50 Hz)"),
    ("nousb-eco500", ["ecohz 500", "detach 200 eco"], "no USB: economy at 500 Hz, LEDs on (mode key)"),
    ("nousb-eco250", ["ecohz 250", "detach 200 eco"], "no USB: economy at 250 Hz, LEDs on (mode key)"),
    ("nousb-halt", ["ecohz 1000", "detach 200 halt"], "no USB: floor (no scanning, LEDs off)"),
    ("nousb-spin", ["detach 200 spin"], "no USB: core busy, no scanning, LEDs off (CPU share)"),
    ("nousb-eco-bt", ["mode 2", "detach 200 eco"], "no USB: economy + Bluetooth 2 connected"),
    ("nousb-perf-bt", ["detach 200 perf"], "no USB: performance + Bluetooth 2 connected"),
    # deep sleep, measured on top of a known load: the whole keyboard white (supply kept on, frame latched) lifts the
    # reading above the ~30.6 mA telemetry floor, so differences between sleep variants stay visible
    ("nousb-halt-led", ["mode usb", "leds force", "bright 96", "power perf", "detach 200 halt"],
     "no USB + white LEDs: halt, core 216 MHz in WFI"),
    ("nousb-sleep216-led", ["sleepclk 216", "detach 200 sleep"], "no USB + white LEDs: sleep, core 216 MHz"),
    ("nousb-sleep8-led", ["sleepclk 8", "detach 200 sleep"], "no USB + white LEDs: sleep, core 8 MHz HICK, PLL off"),
    ("nousb-sleep8", ["leds on", "power auto", "detach 200 sleep"], "no USB: sleep 8 MHz, LEDs off (raw, floor?)"),
    # economy with the LEDs off: core at 216 MHz vs 8 MHz (a scan is slower at 8 MHz, so the sensors stay powered longer)
    ("nousb-eco216-500", ["mode usb", "leds off", "ecoclk 216", "ecohz 500", "detach 200 eco"], "no USB, LEDs off: economy 500 Hz, 216 MHz"),
    ("nousb-eco8-500", ["ecoclk 8", "detach 200 eco"], "no USB, LEDs off: economy 500 Hz, 8 MHz"),
    ("nousb-eco216-1k", ["ecoclk 216", "ecohz 1000", "detach 200 eco"], "no USB, LEDs off: economy 1 kHz, 216 MHz"),
    ("nousb-eco8-1k", ["ecoclk 8", "detach 200 eco"], "no USB, LEDs off: economy 1 kHz, 8 MHz"),
]
RESTORE = ["power auto", "leds on", "bright 96", "ecohz auto", "sleepclk 8", "ecoclk 216", "mode usb"]


def telemetry():
    out = subprocess.run(["ioreg", "-l", "-w0", "-r", "-c", "AppleSmartBattery"], capture_output=True,
                         text=True).stdout
    m = re.search(r'"PowerOutDetails" = \(\{([^}]*)\}', out)
    if not m:
        raise SystemExit("no PowerOutDetails in AppleSmartBattery (not a MacBook with USB-C telemetry?)")
    vals = dict(re.findall(r'"(\w+)"=(-?\d+)', m.group(1)))
    return int(vals["AccumulatedPower"]), int(vals["AccumulatorCount"]), int(vals.get("Current", 0))


def drain(fd, seconds=0.2):
    if fd is None:
        time.sleep(seconds)
        return ""
    data = b""
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if r:
            try:
                data += os.read(fd, 4096)
            except BlockingIOError:
                pass
    return data.decode("utf-8", "replace")


def send(fd, cmd):
    for ch in (cmd + "\r").encode():
        os.write(fd, bytes([ch]))
        time.sleep(0.002)
    return drain(fd, 0.4)


def wait_update(fd, after_count, timeout=150):
    end = time.time() + timeout
    while time.time() < end:
        drain(fd, 1.0)
        p, c, cur = telemetry()
        if c != after_count:
            return p, c, cur
    raise SystemExit("telemetry did not update for 150 s")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    ap.add_argument("--windows", type=int, default=2, help="full 1-minute windows per config (default 2)")
    ap.add_argument("--only", help="comma-separated config names")
    ap.add_argument("--out", default=None, help="CSV path (default backups/<date>-power-bench.csv)")
    a = ap.parse_args()
    round1 = [c for c in CONFIGS if c[0] in ("perf", "eco", "perf-ledoff", "eco-ledoff", "sleep", "halt", "eco-bt",
                                             "perf-again")]
    configs = [c for c in CONFIGS if c[0] in a.only.split(",")] if a.only else round1
    if a.only:  # keep the order given on the command line
        configs = [next(c for c in CONFIGS if c[0] == n) for n in a.only.split(",")]
    repo = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = a.out or os.path.join(repo, "backups", datetime.date.today().isoformat() + "-power-bench.csv")

    fd = open_raw(a.port or find_port())
    rows = []
    try:
        drain(fd, 0.6)
        send(fd, "unlock")  # power halt / spin and detach stop the keys for a while: the console wants it said
        for name, cmds, what in configs:
            detach = any(c.startswith("detach ") for c in cmds)
            state = send(fd, "battery")
            for cmd in cmds:
                if cmd.startswith("detach "):
                    state += send(fd, "power")
                    secs = int(cmd.split()[1])
                    for ch in (cmd + "\r").encode():  # no read-back: the port vanishes 50 ms after this
                        os.write(fd, bytes([ch]))
                        time.sleep(0.002)
                    time.sleep(0.3)
                    try:
                        os.close(fd)         # the keyboard leaves the bus now
                    except OSError:
                        pass
                    fd = None
                    back_at = time.time() + secs
                else:
                    send(fd, cmd)
            if not detach:
                time.sleep(1.5)
                state += send(fd, "power")
            scans = re.search(r"scans/s (\d+)", state)
            pc14 = re.search(r"PC14 (\d)", state)
            _, c0, _ = telemetry()
            p1, c1, _ = wait_update(fd, c0)          # mixed window: thrown away
            windows = a.windows
            if detach:                               # as many full windows as fit before it comes back
                windows = max(1, int((back_at - time.time()) // 62) - 0)
            for w in range(windows):
                p2, c2, cur = wait_update(fd, c1)
                mw = (p2 - p1) / max(1, c2 - c1)
                row = {"config": name, "window": w + 1, "mW": round(mw, 1), "mA_at_5V": round(mw / 5.0, 1),
                       "seconds": c2 - c1, "scans_per_s": scans.group(1) if scans else "",
                       "pc14": pc14.group(1) if pc14 else "", "what": what,
                       "time": datetime.datetime.now().strftime("%H:%M:%S")}
                rows.append(row)
                print(f"{row['time']}  {name:12s} window {w + 1}: {mw:7.1f} mW  {mw / 5:6.1f} mA  "
                      f"(scans/s {row['scans_per_s']}, PC14 {row['pc14']})", flush=True)
                p1, c1 = p2, c2
            if detach:
                while time.time() < back_at + 3:
                    time.sleep(1)
                for _ in range(60):          # the port comes back when the host configures it again
                    try:
                        fd = open_raw(a.port or find_port())
                        break
                    except (SystemExit, OSError):
                        time.sleep(1)
                drain(fd, 1.0)
    finally:
        if fd is not None:
            for cmd in RESTORE:
                try:
                    send(fd, cmd)
                except OSError:
                    pass
            os.close(fd)

    with open(out, "w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=list(rows[0].keys()) if rows else ["config"])
        w.writeheader()
        w.writerows(rows)
    print(f"\nsaved {out}")
    print("\nmean per config:")
    for name, _, what in configs:
        vals = [r["mW"] for r in rows if r["config"] == name]
        if vals:
            m = sum(vals) / len(vals)
            print(f"  {name:12s} {m:7.1f} mW  {m / 5:6.1f} mA   {what}")


if __name__ == "__main__":
    main()
