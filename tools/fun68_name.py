"""Bluetooth names of the FUN68 running our example 08 (stdlib only, macOS/Linux).

  python3 -I tools/fun68_name.py list
  python3 -I tools/fun68_name.py set 1 "FUN68 своя"          # name for Bluetooth 1 (Fn+E), kept in flash
  python3 -I tools/fun68_name.py set 1 "FUN68 своя" --pair   # ...and start pairing on it right away
  python3 -I tools/fun68_name.py reset 1                      # back to "FUN68 BT1"
  python3 -I tools/fun68_name.py pair 2                       # pairing on Bluetooth 2, like holding Fn+R

The name goes to the radio chip (PAN1080) only when pairing starts, and the computer remembers the name it saw
at pairing. So after a rename: pair that channel again and, if the computer already knew it, forget the old entry.
Up to 20 UTF-8 bytes: Latin letters take 1 byte, Cyrillic 2, most emoji 4.
Talks to the keyboard's serial console (the same port as tools/serial_term.py).
"""
import argparse
import os
import select
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from serial_term import find_port, open_raw  # noqa: E402

NAME_BYTES = 20


def read_lines(fd, seconds):
    buf = b""
    end = time.time() + seconds
    while time.time() < end:
        r, _, _ = select.select([fd], [], [], 0.05)
        if not r:
            continue
        try:
            buf += os.read(fd, 4096)
        except BlockingIOError:
            continue
        while b"\n" in buf:
            line, buf = buf.split(b"\n", 1)
            yield line.decode("utf-8", "replace").strip("\r")


def run(fd, cmd):
    for ch in (cmd + "\r").encode():
        os.write(fd, bytes([ch]))
        time.sleep(0.002)
    echoed = False
    for line in read_lines(fd, 5.0):
        if not echoed and line.endswith(cmd):  # the keyboard echoes what we typed
            echoed = True
            continue
        if line.startswith(("name ", "pairing ", "mode:")):
            print(line)
        elif line.startswith("ok"):
            if line != "ok":
                print(line[3:])
            return True
        elif line.startswith("error"):
            print(line[6:], file=sys.stderr)
            return False
    print("no answer: is example 08 (or later) running?", file=sys.stderr)
    return False


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--port")
    sub = ap.add_subparsers(dest="what", required=True)
    sub.add_parser("list")
    s = sub.add_parser("set")
    s.add_argument("channel", type=int, choices=[1, 2, 3])
    s.add_argument("name")
    s.add_argument("--pair", action="store_true")
    r = sub.add_parser("reset")
    r.add_argument("channel", type=int, choices=[1, 2, 3])
    r.add_argument("--pair", action="store_true")
    p = sub.add_parser("pair")
    p.add_argument("channel", type=int, choices=[1, 2, 3])
    a = ap.parse_args()

    if a.what == "set":
        name = a.name.strip()
        size = len(name.encode())
        if not name or size > NAME_BYTES or any(ord(c) < 0x20 or ord(c) == 0x7F for c in name):
            raise SystemExit(f"name must be 1..{NAME_BYTES} bytes of printable text; this one is {size} bytes")
        if name == "default":
            raise SystemExit('"default" is the reset word; use: reset CHANNEL')

    fd = open_raw(a.port or find_port())
    try:
        for _ in read_lines(fd, 0.6):  # greeting after DTR
            pass
        if a.what == "list":
            ok = run(fd, "name")
        elif a.what == "pair":
            ok = run(fd, f"pair {a.channel}")
        else:
            ok = run(fd, f"name {a.channel} {name if a.what == 'set' else 'default'}")
            if ok and a.pair:
                ok = run(fd, f"pair {a.channel}")
                print("The key blinks fast: connect the new name in the computer's Bluetooth settings now (30 s).")
    finally:
        os.close(fd)
    raise SystemExit(0 if ok else 1)


if __name__ == "__main__":
    main()
