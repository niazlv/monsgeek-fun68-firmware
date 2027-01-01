"""Checks our firmware's MonsGeek-driver compatibility (docs/14-monsgeek-protocol.md) the way the driver talks to it.

  python3 -I tools/ry_check.py          # read like the driver on connect, print a summary
  python3 -I tools/ry_check.py --write  # also: change Q's actuation and mode through the driver commands, read back,
                                        # put everything back
  python3 -I tools/ry_check.py --macro  # the Macro page: 0x0B / 0x8B, a key bound to a macro as [9, how, which, 0]
  python3 -I tools/ry_check.py --light  # the light page: effect, speed, brightness, colour (0x07/0x87) and a user
                                        # picture (0x0C/0x8C), read back, then the light put back
  ... --dongle                          # any of them through the 2.4 GHz dongle (the keyboard on it: Fn+Y)

Refuses to send anything but reads unless the keyboard answers our diagnostics (0xF0 -> "F68M"): on the stock firmware
some of these commands write flash. Never sends 0x01 (factory reset), 0xAC (flash chip erase) or 0x1C/0x1E.
"""
import json
import sys
import time

sys.path.insert(0, __import__("os").path.dirname(__file__))
from fun68_read import hid  # noqa: E402
from fun68_hidcon import Con  # noqa: E402

NEVER = {0x01, 0xAC, 0x1C, 0x1E}


def frame(*b):
    buf = list(b) + [0] * (64 - len(b))
    if buf[0] in NEVER:
        raise SystemExit(f"refused: {buf[0]:#04x}")
    buf[7] = 255 - (sum(buf[:7]) & 255)
    return buf


def frame8(*b):
    """0x07 / 0x08: the sum goes in byte 8 (Bit8)"""
    buf = list(b) + [0] * (64 - len(b))
    buf[8] = 255 - (sum(buf[:8]) & 255)
    return buf


def picture(h, write=None):
    """picture 2, the app's way: written in 7 chunks of 56, the last 42; read in 6 pages"""
    for c in range(7 if write else 0):
        n = 42 if c == 6 else 56
        f = [0x0C, 2, 0xFF, c, n, 1 if c == 6 else 0, 0, 0] + write[c * 56:c * 56 + n] + [0] * (56 - n)
        f[7] = 255 - (sum(f[:7]) & 255)
        xfer(h, f, read=False)
    return None if write else [x for page in range(6) for x in xfer(h, frame(0x8C, 2, 0xFF, page))[:64]]


def light_check(h):
    con = Con(h, False, DONGLE)
    con.xfer()
    text = con.command("fx json")
    look = json.loads(text[text.index("{"):text.rindex("}") + 1])  # the protocol knows 24 effects, ours are 40
    pic_was = picture(h)
    was = xfer(h, frame(0x87))[:9]
    print("0x87 before:", " ".join(f"{x:02X}" for x in was))
    xfer(h, frame8(0x07, 4, 4 - 3, 3, 1 << 4 | 8, 0, 0, 0), read=False)  # Drift, speed 3, bright 3, left, rainbow
    time.sleep(0.05)
    got = xfer(h, frame(0x87))[:9]
    print("0x87 after Drift / speed 3 / bright 3 / left / rainbow:", " ".join(f"{x:02X}" for x in got))
    ok = got[1:5] == [4, 1, 3, 0x18]
    xfer(h, frame8(0x07, 1, 2, 2, 7, 0xFF, 0x40, 0x00), read=False)  # Always on, one colour
    time.sleep(0.05)
    got = xfer(h, frame(0x87))[:9]
    print("0x87 after Always On / orange:", " ".join(f"{x:02X}" for x in got))
    ok &= got[1] == 1 and got[4] == 7 and got[5:8] == [0xFF, 0x40, 0x00]
    bad = frame8(0x07, 18, 0, 4, 8, 0, 0, 0)
    bad[8] ^= 1  # a wrong sum: must be ignored
    xfer(h, bad, read=False)
    ok &= xfer(h, frame(0x87))[1] == 1
    pic = [(i * 7) & 255 for i in range(378)]
    picture(h, pic)
    back = picture(h)
    # slots without a key read 0: compare only the bytes the picture can hold
    same = sum(1 for i in range(378) if back[i] == pic[i])
    keys = sum(1 for i in range(378) if back[i] != 0 or pic[i] == 0)
    print(f"picture 2: {same} of 378 bytes read back as written ({keys} belong to keys or are 0)")
    ok &= same >= 68 * 3
    picture(h, pic_was[:378])
    con.command("fx " + " ".join(f"{k} {look[k]}" for k in "esbom") + f" c1 {look['c'][0]}")
    text = con.command("fx json")
    ok &= picture(h) == pic_was and json.loads(text[text.index("{"):text.rindex("}") + 1])["c"] == look["c"]
    print("light check:", "ok" if ok else "FAILED")
    return ok


def macro_check(h):
    """the app's Macro page: write macro 15 ("Ok") with 0x0B, read it back with 0x8B, bind it to Esc as [9, 0, 15, 0]
    with a one-key 0x0A, read the action back with 0x8A; Esc is put back after"""
    data = [1, 0, 0x12, 0x8A, 0x12, 0x0A, 0x0E, 0x8A, 0x0E, 0x0A]
    f = [0x0B, 15, 0, 56, 1, 0, 0, 0] + data + [0] * (56 - len(data))
    f[7] = 255 - (sum(f[:7]) & 255)
    xfer(h, f, read=False)
    time.sleep(0.15)  # it goes to flash in the main loop
    back = []
    for page in range(4):
        back += xfer(h, frame(0x8B, 15, page))[:64]
    ok = back[:len(data)] == data and not any(back[len(data):256])
    print("macro 15 read back:", " ".join(f"{x:02X}" for x in back[:12]), "ok" if ok else "DIFFERENT")
    prof = xfer(h, frame(0x84))[1]
    esc = 1  # slot 1
    was = xfer(h, frame(0x8A, prof, 0xFF, 0, 0))[4:8]
    try:
        xfer(h, frame(0x0A, prof, esc, 0, 0, 0, 0, 0, 9, 0, 15, 0), read=False)
        time.sleep(0.05)
        got = xfer(h, frame(0x8A, prof, 0xFF, 0, 0))[4:8]
        print("Esc after [9, 0, 15, 0]:", got)
        ok &= got == [9, 0, 15, 0]
    finally:
        xfer(h, frame(0x0A, prof, esc, 0, 0, 0, 0, 0, *was), read=False)
        time.sleep(0.05)
        back_esc = xfer(h, frame(0x8A, prof, 0xFF, 0, 0))[4:8]
        print("Esc put back:", back_esc)
        ok &= back_esc == was
        f = [0x0B, 15, 0, 56, 1, 0, 0, 0] + [0] * 56  # macro 15 emptied: the test leaves nothing behind
        f[7] = 255 - (sum(f[:7]) & 255)
        xfer(h, f, read=False)
        time.sleep(0.15)
        ok &= not any(xfer(h, frame(0x8B, 15, 0))[:64])
    print("macro check:", "ok" if ok else "FAILED")
    return ok


DONGLE = "--dongle" in sys.argv


def air(h, *b):
    """the dongle's own commands: 0xF7 is an answer waiting, 0xFC take it (docs/05-radio.md)"""
    h.send_feature_report([0] + frame(*b))
    r = list(h.get_feature_report(0, 65))
    return r[1:] if len(r) == 65 else r


def xfer_dongle(h, buf, read):
    for _ in range(8):  # one in a few hundred is lost on the air
        h.send_feature_report([0] + buf)
        end = time.monotonic() + (0.4 if read else 0.03)
        while time.monotonic() < end:
            if air(h, 0xF7)[0]:
                r = air(h, 0xFC)
                if read and r[0] == (0xF2 if buf[0] == 0xF1 else buf[0]) or read and buf[0] & 0x80 and buf[0] not in (0x8F, 0xF1):
                    return r
            time.sleep(0.002)
        if not read:
            return None
    raise SystemExit(f"no answer to {buf[0]:#04x} through the dongle")


def xfer(h, buf, read=True):
    if DONGLE:
        return xfer_dongle(h, buf, read)
    h.send_feature_report([0] + buf)
    if not read:
        return None
    time.sleep(0.01)
    r = list(h.get_feature_report(0, 65))
    return r[1:] if len(r) == 65 else r


def slot(pos, group):
    return pos * 6 + group + 1


def main():
    write = "--write" in sys.argv
    for d in hid.enumerate(0x3151, 0x5038 if DONGLE else 0x5030):
        if d["usage_page"] == 0xFFFF and d["usage"] == 2:
            h = hid.device()
            h.open_path(d["path"])
            break
    else:
        raise SystemExit("vendor interface not found")
    info = xfer(h, frame(0x8F))
    dev = int.from_bytes(bytes(info[1:5]), "little")
    ver = info[7] | info[8] << 8
    if DONGLE:  # 0xF0 is for the cable only; our console answers the air
        ours = xfer(h, [0xF1, int(time.time()) & 255, 0] + [0] * 61)[0] == 0xF2
    else:
        ours = bytes(xfer(h, frame(0xF0))[1:5]) == b"F68M"
    print(f"0x8F: dev_id {dev}, version {ver:#06x}; ours: {ours}")
    if not ours:
        raise SystemExit("not our firmware: stopping (reads only would be fine, but this tool is for our firmware)")
    if "--light" in sys.argv:
        raise SystemExit(0 if light_check(h) else 1)
    if "--macro" in sys.argv:
        raise SystemExit(0 if macro_check(h) else 1)
    prof = xfer(h, frame(0x84))[1]
    print(f"0x84: profile {prof}")
    layer0 = []
    for page in range(8):
        layer0 += xfer(h, frame(0x8A, prof, 0xFF, page, 0))
    keys = {i // 4: layer0[i:i + 4] for i in range(0, 512, 4) if any(layer0[i:i + 4])}
    print(f"0x8A layer 0: {len(keys)} slots used; Esc {keys.get(1)}, Q {keys.get(slot(1, 1))}, Fn {keys.get(slot(10, 4))}"
          f", CapsLock {keys.get(slot(0, 2))}")
    modes = xfer(h, frame(0xE5, 0x07, 1, 0)) + xfer(h, frame(0xE5, 0x07, 1, 1))
    press = []
    for page in range(4):
        r = xfer(h, frame(0xE5, 0x00, 1, page))
        press += [r[2 * i] | r[2 * i + 1] << 8 for i in range(32)]
    q = slot(1, 1)
    print(f"0xE5/07 mode of Q: {modes[q]:#04x}, W: {modes[slot(2, 1)]:#04x}; 0xE5/00 press of Q: {press[q]} "
          f"({press[q] / 200:.3f} mm), Esc: {press[1]}")
    fn = []
    for page in range(8):
        fn += xfer(h, frame(0x90, 0, 0, 0xFF, page))
    print(f"0x90 Fn layer: Fn+1 {fn[4 * slot(1, 0):4 * slot(1, 0) + 4]}, Fn+E {fn[4 * slot(3, 1):4 * slot(3, 1) + 4]}")
    print("0x89", xfer(h, frame(0x89))[:6], "0x91", xfer(h, frame(0x91))[8:16], "0x87", xfer(h, frame(0x87))[:8])
    unknown = xfer(h, frame(0x80, 1, 2, 3))
    print("0x80 (echo expected):", unknown[:4])
    if not write:
        return
    # change Q: press 1.5 mm, rapid trigger on, then back
    old_press, old_mode = press[q], modes[q]
    xfer(h, frame(0x65, 0x07, 0, q, 0, 0, 0, 0, 0x80), read=False)
    xfer(h, frame(0x65, 0x00, 0, q, 1, 0, 0, 0, 300 & 255, 300 >> 8), read=False)
    time.sleep(0.3)
    m = xfer(h, frame(0xE5, 0x07, 0, q))[0]
    p = xfer(h, frame(0xE5, 0x00, 0, q))
    print(f"after the driver's write: Q mode {m:#04x}, press {p[0] | p[1] << 8} (asked 300 = 1.5 mm, ours rounds to 20 um)")
    xfer(h, frame(0x65, 0x07, 0, q, 0, 0, 0, 0, old_mode), read=False)
    xfer(h, frame(0x65, 0x00, 0, q, 1, 0, 0, 0, old_press & 255, old_press >> 8), read=False)
    time.sleep(0.3)
    m = xfer(h, frame(0xE5, 0x07, 0, q))[0]
    p = xfer(h, frame(0xE5, 0x00, 0, q))
    print(f"put back: Q mode {m:#04x}, press {p[0] | p[1] << 8}")


if __name__ == "__main__":
    main()
