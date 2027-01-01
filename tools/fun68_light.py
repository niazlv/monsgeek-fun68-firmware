#!/usr/bin/env python3
"""Read or set the STOCK firmware's lighting over the vendor HID interface, the same way the MonsGeek driver does.

  python3 -I tools/fun68_light.py get
  python3 -I tools/fun68_light.py white   # the white the user picked with Fn keys on v506: 87 01 02 04 06 FA FF FA
  python3 -I tools/fun68_light.py set MODE BRIGHT RRGGBB [SPEED] [OPTION_HEX]

On v506 the option byte the driver sends for a custom colour (0x07) shows a segmented multicolour effect,
not the colour; the white the user selected with the keyboard's own Fn keys read back as option 0x06.

Only two commands are ever sent (from the driver's setLightSetting / getLightSetting):
  7   SET_LEDPARAM: [7, mode, 4 - speed, bright 0..4, option<<4 | 7 (normal) / 8 (dazzle), r, g, b, cs]
      checksum "Bit8": byte 8 = 255 - (sum of bytes 0..7) & 255
  135 GET_LEDPARAM: checksum "Bit7", reply [_, mode, 4 - speed, bright, option, r, g, b]
Modes (driver LightList): 0 off, 1 always on, 2 breath, 3 neon, 4 wave, ...
The driver itself replaces pure white FFFFFF with FAFFFA before sending.
Refuses to run unless the keyboard runs the stock firmware (ours answers 0xF0 with "F68M"; it reports 0x0505 since
the MonsGeek-driver compatibility, 0x0001 before).
"""
import importlib.util
import pathlib
import sys

_spec = importlib.util.spec_from_file_location("fun68_read", pathlib.Path(__file__).with_name("fun68_read.py"))
fr = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(fr)

SET_LEDPARAM, GET_LEDPARAM, GET_INFOR = 7, 135, 0x8F
MODES = {0: "off", 1: "always on", 2: "breath", 3: "neon", 4: "wave"}


def raw_query(h, buf):
    h.send_feature_report([0] + buf)
    r = list(h.get_feature_report(0, 65))
    return r[1:] if r and r[0] == 0 and len(r) == 65 else r


def pad(buf):
    return buf + [0] * (64 - len(buf))


def bit7(buf):
    buf = pad(buf)
    buf[7] = 255 - (sum(buf[:7]) & 255)
    return buf


def bit8(buf):
    buf = pad(buf)
    buf[8] = 255 - (sum(buf[:8]) & 255)
    return buf


def get(h):
    r = raw_query(h, bit7([GET_LEDPARAM]))
    mode, speed, bright, opt = r[1], 4 - r[2], r[3], r[4]
    print(f"mode {mode} ({MODES.get(mode, '?')}), speed {speed}, brightness {bright}, option 0x{opt:02X}, "
          f"colour {r[5]:02X}{r[6]:02X}{r[7]:02X}")


def set_light(h, mode, bright, rgb, speed=2, option=0x07):
    r, g, b = (rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255
    buf = bit8([SET_LEDPARAM, mode, 4 - speed, bright, option, r, g, b])
    h.send_feature_report([0] + buf)
    print("sent:", " ".join(f"{x:02X}" for x in buf[:9]))


def main():
    if len(sys.argv) < 2:
        raise SystemExit(__doc__)
    h, _ = fr.open_vendor()
    info = raw_query(h, bit7([GET_INFOR]))
    dev_id = int.from_bytes(bytes(info[1:5]), "little")
    version = info[7] | info[8] << 8
    diag = raw_query(h, bit7([0xF0]))  # our firmware answers "F68M"; the stock echoes
    ours = bytes(diag[1:5]) == b"F68M"
    if dev_id != 2811 or version == 0x0001 or ours:
        raise SystemExit(f"refused: dev_id {dev_id}, version {version:#06x} - not the stock FUN68 firmware")
    print(f"stock firmware: dev_id {dev_id}, version {version}")
    cmd = sys.argv[1]
    if cmd == "white":
        set_light(h, 1, 4, 0xFAFFFA, 2, 0x06)
    elif cmd == "set":
        set_light(h, int(sys.argv[2]), int(sys.argv[3]), int(sys.argv[4], 16),
                  int(sys.argv[5]) if len(sys.argv) > 5 else 2,
                  int(sys.argv[6], 16) if len(sys.argv) > 6 else 0x07)
    elif cmd != "get":
        raise SystemExit(__doc__)
    get(h)


if __name__ == "__main__":
    main()
