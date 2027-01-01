"""The example-08 console over HID feature reports (src/aircon.c): what keytrace uses without the serial port.

  python3 -I tools/fun68_hidcon.py "stats" "cfg json"         # over the cable: our vendor interface 0xFFFF
  python3 -I tools/fun68_hidcon.py --bt "power"                # over Bluetooth: the radio's vendor collection 0xFF55
  python3 -I tools/fun68_hidcon.py --24 "power"                # through the 2.4 GHz dongle (3151:5038)

Protocol: host -> [0xF1, seq, n, n bytes of input], keyboard -> [0xF2, seq, n, n bytes of output]; n == 61: more.
USB: feature report 0 (SET, then GET). Bluetooth: output report 6 = [0x55, 64 bytes] (the radio passes 0x55 reports to
the keyboard; never send 0xAA ones), the answer comes as input report 6 = [0x55, 64 bytes].
Dongle: SET as on USB, it passes 0xF1 on; the answer waits in it: 0xF7 -> byte 0 = 1 when there is one, 0xFC, then GET.
Never send it 0xF8 (pairing), 0x7A, 0x7F (its bootloader).
Over Bluetooth macOS lets a process open the keyboard only with Input Monitoring (the device has a keyboard in it).
"""
import sys
import time

sys.path.insert(0, __import__("os").path.dirname(__file__))
from fun68_read import hid  # noqa: E402

VID = 0x3151


def open_dev(bt, dongle=False):
    want = [(0x5027, 0xFF55)] if bt else [(0x5038 if dongle else 0x5030, 0xFFFF)]
    for pid, page in want:
        for d in hid.enumerate(VID, pid):
            if d["usage_page"] == page and (d["usage"] == 2 or not dongle):
                h = hid.device()
                h.open_path(d["path"])
                return h, d
    raise SystemExit("not found: " + ("Bluetooth FUN68 (connect it first)" if bt else "the 2.4 GHz dongle" if dongle else
                                       "FUN68 vendor interface on USB"))


class Con:
    def __init__(self, h, bt=False, dongle=False):
        # not from 0: the number of the last run would make the first request look like its repeat
        self.h, self.bt, self.dongle, self.seq = h, bt, dongle, time.time_ns() >> 20 & 0xFF
        self.polls = 0
        if bt:
            import ctypes
            from fun68_read import _lib
            _lib.hid_write.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t]
            _lib.hid_read_timeout.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_size_t, ctypes.c_int]
            self.lib, self.buf = _lib, ctypes.create_string_buffer(80)
            while self.lib.hid_read_timeout(self.h.h, self.buf, 80, 30) > 0:
                pass

    def xfer(self, data=b""):
        self.seq = (self.seq + 1) & 0xFF
        req = bytes([0xF1, self.seq, len(data)]) + data
        req += bytes(64 - len(req))
        self.polls += 1
        if self.bt:
            out = bytes([6, 0x55]) + req
            for _ in range(5):  # again with the same number: the keyboard answers the same
                self.lib.hid_write(self.h.h, out, len(out))
                end = time.monotonic() + 0.4  # not "until nothing comes": the typing comes here as well
                while (left := end - time.monotonic()) > 0:
                    n = max(0, self.lib.hid_read_timeout(self.h.h, self.buf, 80, int(left * 1000) + 1))
                    r = self.buf.raw[:n]
                    if len(r) >= 66 and r[0] == 6 and r[1] == 0x55 and r[2:4] == bytes([0xF2, self.seq]):
                        return r[5:5 + r[4]], r[4] == 61
            raise SystemExit(f"no answer to seq {self.seq} over Bluetooth")
        if self.dongle:
            return self._dongle(req)
        self.h.send_feature_report(bytes([0]) + req)
        for _ in range(40):
            r = bytes(self.h.get_feature_report(0, 65))
            if len(r) == 65:
                r = r[1:]
            if r[:2] == bytes([0xF2, self.seq]):
                return r[3:3 + r[2]], r[2] == 61
            time.sleep(0.005)
        raise SystemExit(f"no answer to seq {self.seq}")

    def _dongle(self, req):
        def ask(cmd):  # the dongle's own commands: answered at once
            self.h.send_feature_report(bytes([0, cmd]) + bytes(6) + bytes([255 - cmd]) + bytes(56))
            r = bytes(self.h.get_feature_report(0, 65))
            return r[1:] if len(r) == 65 else r

        for _ in range(8):  # asked again with the same number: the keyboard repeats its answer
            self.h.send_feature_report(bytes([0]) + req)
            end = time.time() + 0.25
            while time.time() < end:
                if ask(0xF7)[0]:
                    r = ask(0xFC)
                    if r[:2] == bytes([0xF2, self.seq]):
                        return r[3:3 + r[2]], r[2] == 61
                time.sleep(0.001)
        raise SystemExit(f"no answer to seq {self.seq} through the dongle")

    def command(self, text, quiet_s=0.6, limit_s=20):
        out, data, t0, last = b"", (text + "\r").encode(), time.time(), time.time()
        while data:
            chunk, data = data[:61], data[61:]
            got, _ = self.xfer(chunk)
            out += got
        while time.time() - t0 < limit_s:
            got, more = self.xfer()
            out += got
            if got:
                last = time.time()
            if b"\nok\r\n" in out or out.startswith(b"ok\r\n") or b"\nerror" in out or out.startswith(b"error"):
                if not more:
                    break
            if not got and time.time() - last > quiet_s:
                break
            if not more and not self.bt:
                time.sleep(0.02)
        return out.decode(errors="replace")


def main():
    args = sys.argv[1:]
    bt = "--bt" in args
    dongle = "--24" in args
    args = [a for a in args if a not in ("--bt", "--24")]
    h, d = open_dev(bt, dongle)
    c = Con(h, bt, dongle)
    c.xfer()  # start: the keyboard begins to keep its output for us
    c.xfer()
    for cmd in args:
        t = time.time()
        out = c.command(cmd)
        print(f"> {cmd}   ({len(out)} bytes in {time.time() - t:.2f} s, {c.polls} reads)")
        print(out.rstrip())
    h.close()


if __name__ == "__main__":
    main()
