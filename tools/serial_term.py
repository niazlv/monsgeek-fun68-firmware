"""Minimal serial terminal for the FUN68 demo firmware (stdlib only, macOS/Linux).

  python3 -I tools/serial_term.py                    # print what the keyboard sends for 5 s
  python3 -I tools/serial_term.py --seconds 0        # keep printing until Ctrl-C
  python3 -I tools/serial_term.py --send info        # type a command (example 03), print the answer
  python3 -I tools/serial_term.py --port /dev/cu.usbmodemF68_00011

Finds /dev/cu.usbmodem* (macOS) or /dev/ttyACM* (Linux) automatically. Raises DTR by opening the port,
which is what the firmware waits for (tud_cdc_connected()).
"""
import argparse
import glob
import os
import select
import sys
import termios
import time


def find_port():
    ports = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
    if not ports:
        raise SystemExit("no USB serial port found (is example 02/03 running?)")
    return ports[0]


def open_raw(path):
    fd = os.open(path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
    attrs = termios.tcgetattr(fd)
    attrs[0] = 0                                   # iflag
    attrs[1] = 0                                   # oflag
    attrs[2] = termios.CS8 | termios.CREAD | termios.CLOCAL | termios.HUPCL
    attrs[3] = 0                                   # lflag: raw
    attrs[4] = attrs[5] = termios.B115200          # baud is ignored by USB CDC
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    return fd


def pump(fd, seconds):
    end = None if seconds == 0 else time.time() + seconds
    while end is None or time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.1)
        if r:
            try:
                data = os.read(fd, 4096)
            except BlockingIOError:
                continue
            except OSError:  # ENXIO: the keyboard left the bus (e.g. after "iap")
                print("\n[serial_term] port closed: the device left the bus", file=sys.stderr)
                raise SystemExit(0)
            sys.stdout.write(data.decode("utf-8", "replace"))
            sys.stdout.flush()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port")
    ap.add_argument("--seconds", type=float, default=5.0)
    ap.add_argument("--send", action="append", default=[], help="line to type (repeatable)")
    a = ap.parse_args()
    port = a.port or find_port()
    print(f"[serial_term] {port}", file=sys.stderr)
    fd = open_raw(port)
    try:
        pump(fd, 0.5)                              # greeting after DTR
        for line in a.send:
            for ch in line + "\r":
                os.write(fd, ch.encode())
                time.sleep(0.01)
            pump(fd, 0.7)
        if a.seconds:
            pump(fd, a.seconds)
        elif not a.send:
            pump(fd, 0)
    except KeyboardInterrupt:
        pass
    finally:
        try:
            os.close(fd)
        except OSError:
            pass


if __name__ == "__main__":
    main()
