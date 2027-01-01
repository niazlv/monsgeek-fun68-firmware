"""Read-only probe for MonsGeek FUN68 (RY5088) over the vendor HID interface.

Sends ONLY whitelisted GET commands (feature report 0, 64 bytes, checksum Bit7).
Anything else is refused before it reaches the device.
"""
import ctypes
import ctypes.util
import os
import sys


def _hidapi():
    """Homebrew on Apple Silicon and on Intel, then wherever the system finds it (Linux and Windows: not tested)."""
    for p in ("/opt/homebrew/lib/libhidapi.dylib", "/usr/local/lib/libhidapi.dylib"):
        if os.path.exists(p):
            return p
    for n in ("hidapi", "hidapi-hidraw", "hidapi-libusb"):
        p = ctypes.util.find_library(n)
        if p:
            return p
    raise SystemExit("hidapi not found: brew install hidapi")


_lib = ctypes.CDLL(_hidapi())


class _DevInfo(ctypes.Structure):
    pass


_DevInfo._fields_ = [
    ("path", ctypes.c_char_p), ("vendor_id", ctypes.c_ushort), ("product_id", ctypes.c_ushort),
    ("serial_number", ctypes.c_wchar_p), ("release_number", ctypes.c_ushort),
    ("manufacturer_string", ctypes.c_wchar_p), ("product_string", ctypes.c_wchar_p),
    ("usage_page", ctypes.c_ushort), ("usage", ctypes.c_ushort), ("interface_number", ctypes.c_int),
    ("next", ctypes.POINTER(_DevInfo)), ("bus_type", ctypes.c_int),
]
_lib.hid_enumerate.restype = ctypes.POINTER(_DevInfo)
_lib.hid_open_path.restype = ctypes.c_void_p
_lib.hid_open_path.argtypes = [ctypes.c_char_p]
_lib.hid_send_feature_report.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
_lib.hid_get_feature_report.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
_lib.hid_error.restype = ctypes.c_wchar_p
_lib.hid_error.argtypes = [ctypes.c_void_p]
_lib.hid_close.argtypes = [ctypes.c_void_p]


class hid:  # minimal shim with the same surface the code below uses
    @staticmethod
    def enumerate(vid, pid):
        out, p = [], _lib.hid_enumerate(vid, pid)
        while p:
            i = p.contents
            out.append({"path": i.path, "usage_page": i.usage_page, "product_string": i.product_string,
                        "serial_number": i.serial_number, "release_number": i.release_number, "usage": i.usage, "interface_number": i.interface_number})
            p = i.next
        return out

    class device:
        def open_path(self, path):
            _lib.hid_init()
            if sys.platform == "darwin":
                _lib.hid_darwin_set_open_exclusive(0)
            self.h = _lib.hid_open_path(path)
            if not self.h:
                raise OSError(f"open failed: {_lib.hid_error(None)}")

        def send_feature_report(self, data):
            b = bytes(data)
            n = _lib.hid_send_feature_report(self.h, b, len(b))
            if n < 0:
                raise OSError(f"send failed: {_lib.hid_error(self.h)}")

        def get_feature_report(self, rid, size):
            buf = ctypes.create_string_buffer(size)
            buf[0] = bytes([rid])
            n = _lib.hid_get_feature_report(self.h, buf, size)
            if n < 0:
                raise OSError(f"get failed: {_lib.hid_error(self.h)}")
            return list(buf.raw[:n])

        def close(self):
            _lib.hid_close(self.h)


VID, PID = 0x3151, 0x5030
USAGE_PAGE = 0xFFFF

# Whitelist: read-only commands from the driver's CommonKBRY5088 table.
READ_ONLY = {
    143: "GET_USB_VERSION/INFOR (dev_id)",
    128: "GET_RF_VERSION",
    173: "GET_OLED_VERSION",
    174: "GET_MLED_VERSION",
    208: "GET_SKU",
    131: "GET_REPORT (polling)",
    132: "GET_PROFILE",
    133: "GET_LEDONOFF",
    134: "GET_DEBOUNCE",
    135: "GET_LEDPARAM",
    136: "GET_SLEDPARAM",
    137: "GET_KBOPTION",
    145: "GET_SLEEPTIME",
    138: "GET_KEYMATRIX",
    139: "GET_MACRO",
    140: "GET_USERPIC",
    144: "GET_FN",
    151: "GET_CMD_AUTOOSEN",
    229: "GET_MULTI_MAGNETISM",
    240: "OUR_DIAG (own firmware only)",
}
FORBIDDEN = {1, 172}  # factory reset, flash chip erase


def frame(cmd, args=()):
    if cmd in FORBIDDEN or cmd not in READ_ONLY:
        raise SystemExit(f"refused: command {cmd} is not in the read-only whitelist")
    buf = [cmd, *args]
    buf += [0] * (64 - len(buf))
    buf[7] = 255 - (sum(buf[:7]) & 255)
    return buf


def open_vendor():
    for d in hid.enumerate(VID, PID):
        if d["usage_page"] == USAGE_PAGE and d["usage"] == 0x2:
            h = hid.device()
            h.open_path(d["path"])
            return h, d
    raise SystemExit("vendor interface 0xFFFF not found")


def query(h, cmd, args=()):
    h.send_feature_report([0] + frame(cmd, args))
    r = h.get_feature_report(0, 65)
    r = list(r)
    if r and r[0] == 0 and len(r) == 65:
        r = r[1:]
    return r


def main():
    h, d = open_vendor()
    print("opened:", d["product_string"], "| serial:", repr(d["serial_number"]), "| release:", hex(d["release_number"]))
    cmds = [int(x) for x in sys.argv[1:]] or list(READ_ONLY)
    for c in cmds:
        try:
            r = query(h, c)
        except Exception as e:  # noqa: BLE001
            print(f"{c:3d} {READ_ONLY.get(c,'?'):32s} ERROR {e}")
            continue
        print(f"{c:3d} {READ_ONLY.get(c,'?'):32s} {bytes(r[:24]).hex(' ')}")
        if c == 240 and r and r[0] == 240:
            u32 = lambda o: int.from_bytes(bytes(r[o:o + 4]), "little")
            print(f"    -> magic {bytes(r[1:5])!r} failed_starts={r[5]} healthy={r[6]} reset_flags=0x{u32(8):08X} "
                  f"uptime={u32(12)} ms guard_log={u32(16)} last=[{', '.join(hex(u32(20 + 4 * i)) for i in range(4))}] "
                  f"fw=0x{u32(36):04X}")
        if c == 143 and r and r[0] == 143:
            dev_id = int.from_bytes(bytes(r[1:5]), "little")
            print(f"    -> dev_id = {dev_id}")
    h.close()


def backup(out_path):
    import json, time
    h, d = open_vendor()
    res = {"time": time.strftime("%Y-%m-%d %H:%M:%S"), "product": d["product_string"],
           "release": hex(d["release_number"]), "single": {}, "keymatrix": {}, "fn": {},
           "macro": {}, "userpic": {}, "magnetism": {}}

    for c in (143, 128, 173, 174, 208, 131, 132, 133, 134, 135, 136, 137, 145, 151):
        res["single"][str(c)] = bytes(query(h, c)).hex()
    # args are bytes 1.. of the frame (byte 0 is the command)
    for prof in range(4):
        res["keymatrix"][str(prof)] = [bytes(query(h, 138, [prof, 255, pg, 0])).hex() for pg in range(8)]
        for sysi, sysn in enumerate(("win", "mac", "android", "ios")):
            res["fn"][f"{prof}:{sysn}"] = [bytes(query(h, 144, [sysi, prof, 255, pg])).hex() for pg in range(8)]
    for m in range(16):
        res["macro"][str(m)] = [bytes(query(h, 139, [m, pg])).hex() for pg in range(4)]
    for u in range(4):
        res["userpic"][str(u)] = [bytes(query(h, 140, [u, 255, pg])).hex() for pg in range(6)]
    for sub, n in ((7, 2), (0, 4), (1, 4), (6, 4), (2, 4), (3, 4), (4, 4), (10, 8), (5, 2), (9, 2), (252, 2), (251, 2)):
        res["magnetism"][str(sub)] = [bytes(query(h, 229, [sub, 1, pg])).hex() for pg in range(n)]
    h.close()
    with open(out_path, "w") as f:
        json.dump(res, f, indent=1)
    print("saved", out_path)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "backup":
        backup(sys.argv[2])
    else:
        main()
