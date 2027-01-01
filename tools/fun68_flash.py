"""Flash a stock RY5088 image into MonsGeek FUN68 through the vendor IAP bootloader.

Replicates MonsGeek Driver v4 500.2.14 (CommonKBRY5088.upgrade / boot_usb / upgrade_dev):
  enter:    7F 55 AA 55 AA .. .. CS   (Bit7 checksum) on 3151:5030 vendor iface -> 3151:502A
  START:    BA C0 <chunks u16 LE> <len u24 LE>                 (no checksum)
  DATA:     raw 64-byte chunks of image[0x5000:], last chunk zero-padded
  COMPLETE: BA C2 <chunks u16> <sum u32 LE> <len u32 LE>      -> reply byte 4 == 0x55
The vendor bootloader region (0x08000000-0x08004FFF) is never written by this protocol.

Usage:
  python3 -I fun68_flash.py check <fw>          # validate image only, no device I/O
  python3 -I fun68_flash.py flash <fw>          # dry run: shows what would be sent
  python3 -I fun68_flash.py flash <fw> --go     # ENTERS BOOTLOADER (erases app) and flashes
  python3 -I fun68_flash.py flash <fw> --go --expect-iap   # test image that must return to the bootloader
<fw> may be the vendor download (ZIP or raw DEFLATE) or a plain firmwareFile.bin.
"""
import io
import struct
import sys
import time
import zipfile
import zlib

sys.path.insert(0, __import__("os").path.dirname(__file__))
from fun68_read import hid  # noqa: E402  (ctypes hidapi shim, non-exclusive open)

VID = 0x3151
PID_APP, PID_BOOT = 0x5030, 0x502A
EXPECT_DEV_ID = 2811
APP_OFFSET = 0x5000
CHIP_ID = b"AT32F405 8KMKB"


def load_image(path):
    raw = open(path, "rb").read()
    if raw[:2] == b"PK":
        z = zipfile.ZipFile(io.BytesIO(raw))
        print("zip members:", [(i.filename, i.file_size) for i in z.infolist()])
        return z.read("firmwareFile.bin")
    if raw[APP_OFFSET:APP_OFFSET + len(CHIP_ID)] == CHIP_ID:
        return raw
    if raw[:len(CHIP_ID)] == CHIP_ID:  # our own build: image starts at 0x08005000
        print("app-only image (starts at 0x08005000), padding the bootloader area with 0xFF")
        return b"\xff" * APP_OFFSET + raw
    try:
        inner = zlib.decompress(raw, -15)
    except zlib.error as e:
        raise SystemExit(f"not a zip, not raw deflate, not a bin: {e}")
    if inner[:2] == b"PK":
        return load_image_bytes(inner)
    return inner


def load_image_bytes(b):
    z = zipfile.ZipFile(io.BytesIO(b))
    print("zip members:", [(i.filename, i.file_size) for i in z.infolist()])
    return z.read("firmwareFile.bin")


def validate(img):
    ok = True
    print(f"image size: {len(img)} bytes (0x{len(img):X})")
    cid = img[APP_OFFSET:APP_OFFSET + len(CHIP_ID)]
    print("chip-id @0x5000:", cid, "OK" if cid == CHIP_ID else "MISMATCH")
    ok &= cid == CHIP_ID
    sp, reset = struct.unpack_from("<II", img, 0x5200)
    sp_ok = 0x20000000 <= sp <= 0x20020000
    rs_ok = 0x08005200 <= (reset & ~1) < 0x08028000 and reset & 1
    print(f"vector @0x5200: SP=0x{sp:08X} {'OK' if sp_ok else 'BAD'}  Reset=0x{reset:08X} {'OK' if rs_ok else 'BAD'}")
    ok &= sp_ok and bool(rs_ok)
    head = img[:APP_OFFSET]
    uniq = len(set(head))
    print(f"first 0x5000 bytes: {'all 0x%02X' % head[0] if uniq == 1 else f'{uniq} distinct byte values (real code?)'}")
    payload = img[APP_OFFSET:]
    size_ok = len(payload) <= 0x23000
    print(f"fits the 70 erased pages (<= 0x23000): {'OK' if size_ok else 'TOO BIG'}")
    ok &= size_ok
    print(f"payload: {len(payload)} bytes, {-(-len(payload) // 64)} chunks, sum=0x{sum(payload):08X}")
    print(f"dev_id 2811 (FB 0A) occurrences in payload: {payload.count(bytes([0xFB, 0x0A]))}")
    return ok, payload


def find(pid, page=None):
    for d in hid.enumerate(VID, pid):
        if page is None or d["usage_page"] == page:
            return d
    return None


def describe(pid):
    for d in hid.enumerate(VID, pid):
        print(f"   {VID:04x}:{pid:04x} page=0x{d['usage_page']:04X} usage=0x{d['usage']:02X} iface={d['interface_number']} {d['product_string']!r}")


def open_dev(d):
    h = hid.device()
    h.open_path(d["path"])
    return h


def send(h, data):
    buf = list(data) + [0] * (64 - len(data))
    h.send_feature_report([0] + buf[:64])


def recv(h):
    r = h.get_feature_report(0, 65)
    if r and r[0] == 0 and len(r) == 65:
        r = r[1:]
    return r


def bit7(data):
    b = list(data) + [0] * (8 - len(data))
    b[7] = 255 - (sum(b[:7]) & 255)
    return b


def app_info():
    d = find(PID_APP, 0xFFFF)
    if not d or d["usage"] != 0x2:
        d = next((x for x in hid.enumerate(VID, PID_APP) if x["usage_page"] == 0xFFFF and x["usage"] == 0x2), None)
    if not d:
        return None
    h = open_dev(d)
    send(h, bit7([143]))
    r = recv(h)
    h.close()
    if r and r[0] == 143:
        return int.from_bytes(bytes(r[1:5]), "little"), r[8] << 8 | r[7]
    return None


def wait_for(pid, seconds):
    t0 = time.time()
    while time.time() - t0 < seconds:
        if hid.enumerate(VID, pid):
            return True
        time.sleep(0.5)
    return False


def flash(payload, go, expect_iap=False):
    n = -(-len(payload) // 64)
    L = len(payload)
    s = sum(payload)
    start = [0xBA, 0xC0, n & 255, n >> 8, L & 255, (L >> 8) & 255, (L >> 16) & 255]
    complete = [0xBA, 0xC2, n & 255, n >> 8, *struct.pack("<I", s & 0xFFFFFFFF), *struct.pack("<I", L)]
    enter = bit7([0x7F, 0x55, 0xAA, 0x55, 0xAA])
    print("ENTER   :", bytes(enter).hex(" "))
    print("START   :", bytes(start).hex(" "))
    print(f"DATA    : {n} x 64 bytes")
    print("COMPLETE:", bytes(complete).hex(" "))

    in_boot = bool(hid.enumerate(VID, PID_BOOT))
    if not in_boot:
        info = app_info()
        print("app mode, dev_id/version:", info)
        if not info or info[0] != EXPECT_DEV_ID:
            raise SystemExit(f"refusing: device is not dev_id {EXPECT_DEV_ID}")
    else:
        print("already in bootloader (3151:502A)")
    if not go:
        print("dry run: nothing sent. Add --go to enter the bootloader and flash.")
        return

    if not in_boot:
        d = next(x for x in hid.enumerate(VID, PID_APP) if x["usage_page"] == 0xFFFF and x["usage"] == 0x2)
        h = open_dev(d)
        try:
            send(h, enter)
        except OSError as e:
            print("enter send error (board may already be resetting):", e)
        try:
            h.close()
        except Exception:  # noqa: BLE001
            pass
        print("waiting for bootloader 3151:502A ...")
        t_enter = time.time()
        while time.time() - t_enter < 50 and not hid.enumerate(VID, PID_BOOT):
            time.sleep(0.02)
        if not hid.enumerate(VID, PID_BOOT):
            raise SystemExit("bootloader did not appear in 50 s")
        print(f"bootloader appeared {time.time() - t_enter:.2f} s after the enter command")
        time.sleep(1)
    print("bootloader interfaces:")
    describe(PID_BOOT)
    devs = hid.enumerate(VID, PID_BOOT)
    d = next((x for x in devs if x["usage_page"] >= 0xFF00), devs[0])
    h = open_dev(d)

    r = None
    for attempt in range(10):
        time.sleep(0.01)
        send(h, start)
        time.sleep(0.01)
        try:
            r = recv(h)
        except OSError:
            r = None
        if r:
            break
        time.sleep(1)
    print("START reply:", bytes(r[:12]).hex(" ") if r else None)
    if not r:
        raise SystemExit("no reply to START; board stays in bootloader, safe to retry")

    for i in range(n):
        time.sleep(0.01)
        send(h, payload[i * 64:(i + 1) * 64])
        if i % 200 == 0 or i == n - 1:
            print(f"  chunk {i + 1}/{n}")
    time.sleep(0.01)
    send(h, complete)
    time.sleep(0.1)
    try:
        r = recv(h)
    except OSError as e:
        r = None
        print("COMPLETE read error (board may be rebooting):", e)
    print("COMPLETE reply:", bytes(r[:12]).hex(" ") if r else None)
    try:
        h.close()
    except Exception:  # noqa: BLE001
        pass
    ok = bool(r) and r[4] == 0x55
    print("bootloader ACK:", "OK" if ok else "not confirmed")
    if expect_iap:
        # Safety-net test image: no USB of its own; it must hand control back to the bootloader.
        t0 = time.time()
        while time.time() - t0 < 5 and hid.enumerate(VID, PID_BOOT):
            time.sleep(0.02)
        t1 = time.time()
        print(f"bootloader left the bus after {t1 - t0:.2f} s (our firmware starts)")
        while time.time() - t1 < 180:
            if hid.enumerate(VID, PID_BOOT):
                print(f"BOOTLOADER BACK after {time.time() - t1:.2f} s -> safety net works")
                return
            if hid.enumerate(VID, PID_APP):
                print("unexpected: an app 3151:5030 appeared")
                return
            time.sleep(0.05)
        print("bootloader did NOT come back in 180 s")
        return
    print("waiting for app 3151:5030 ...")
    if wait_for(PID_APP, 30):
        time.sleep(1.5)
        print("app back, dev_id/version:", app_info())
    else:
        print("app did not come back in 30 s; still in bootloader -> retry flash")


def main():
    if len(sys.argv) < 3 or sys.argv[1] not in ("check", "flash"):
        raise SystemExit(__doc__)
    img = load_image(sys.argv[2])
    ok, payload = validate(img)
    if not ok:
        raise SystemExit("image failed validation; refusing")
    if sys.argv[1] == "flash":
        flash(payload, go="--go" in sys.argv[3:], expect_iap="--expect-iap" in sys.argv[3:])


if __name__ == "__main__":
    main()
