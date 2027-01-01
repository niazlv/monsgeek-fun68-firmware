"""Compares the predictor on the keyboard with the same code on the Mac: Russian and English text goes in small pieces
through the console command `predict type` and through tools/predict_host.c; the word, the layout, the 4 guesses and the
hit counters must agree after every piece. Also prints how long a guess takes on the chip. Nothing is typed into the
computer; the live counters of `predict` are reset. About 20 s.

  python3 -I tools/predict_board.py [CORPUS_DIR]     # the corpus of tools/gen_predict.py; needs cc

The keyboard must run what this source builds, and no other program may hold its serial port.
"""
import os
import re
import select
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from serial_term import find_port, open_raw  # noqa: E402

CORPUS = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser("~/temp/fun68-firmware/2026-12-30-corpus")
ANSWER = re.compile(r'layout: (\w+) .*?word "(.*?)", next:(.*?) \((\d+) cycles\)\s+live since reset: '
                    r"English typed (\d+)"
                    r"(?:, top guess (\d+) %, among the 4 (\d+) %)?; Russian typed (\d+)"
                    r"(?:, top guess (\d+) %, among the 4 (\d+) %)?", re.S)


def pieces():
    """1..9 letters each, the languages in turn"""
    out = []
    for part in range(4):
        for lang in ("ru", "en"):
            with open(os.path.join(CORPUS, f"subs_{lang}.txt"), encoding="utf-8", errors="ignore") as f:
                lines = f.read(3_000_000).split("\n")[part::20][100:]
            text = re.sub(r"[^a-zа-яё]+", " ", " ".join(lines).lower())[:900]
            at, size = 0, 1
            while at < len(text):
                end = at + size
                while end < len(text) and text[end - 1] == " ":  # the console drops spaces at the end of a line
                    end += 1
                out.append(text[at:end].rstrip())
                at, size = end, size % 9 + 1
    return [p for p in out if p.strip()]


def main():
    text = pieces()
    with tempfile.TemporaryDirectory() as d:
        exe = os.path.join(d, "predict_host")
        src = os.path.join(ROOT, "firmware", "src")
        subprocess.run(["cc", "-O2", "-I" + src, "-o", exe, os.path.join(ROOT, "tools", "predict_host.c"),
                        os.path.join(src, "predict.c")], check=True)
        want = subprocess.run([exe, "--type"], input="\n".join(text) + "\n", capture_output=True, text=True,
                              check=True).stdout.splitlines()
    fd = open_raw(find_port())

    def ask(line, end=b"\r\nok\r\n", seconds=2.0):
        os.write(fd, line.encode())
        got, stop = b"", time.time() + seconds
        while end not in got and time.time() < stop:
            if select.select([fd], [], [], 0.05)[0]:
                try:
                    got += os.read(fd, 4096)
                except BlockingIOError:
                    pass
        return got.decode("utf-8", "replace")

    ask("", b"\0", 0.8)  # the greeting after the port opens
    ask("predict type the quick brown fox jumps over\r")  # `reset` keeps the layout, and the Mac starts in English
    ask("predict reset\r")
    cycles, bad = [], 0
    for piece, w in zip(text, want):
        answer = ask(f"predict type {piece}\r")
        m = ANSWER.search(answer)
        g = [x or "0" for x in m.groups()] if m else None
        have = f"{g[0]}|{m[2]}|{g[2]}|{g[4]} {g[5]} {g[6]}|{g[7]} {g[8]} {g[9]}" if m else answer[-200:]
        if m:
            cycles.append(int(g[3]))
        if have != w:
            bad += 1
            if bad <= 5:
                print(f"differs after {piece!r}:\n  Mac      {w}\n  keyboard {have}")
    os.close(fd)
    cycles.sort()
    print(f"{len(text) - bad} of {len(text)} pieces agree")
    if cycles:
        mean = sum(cycles) / len(cycles)
        print(f"a guess: {mean / 216:.0f} us on average, at most {cycles[-1] / 216:.0f} us (216 MHz)")
    return bad > 0


if __name__ == "__main__":
    sys.exit(main())
