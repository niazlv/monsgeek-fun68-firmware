"""Packs the console texts of the firmware: the formats given to cdc_fmt (firmware/src/cdc_io.h) take 40 % less.

In the C code they are plain literals. The macro cdc_fmt puts \\001 before each, the compiler writes assembly, and this
script, called by the Makefile between the compiler and the assembler, rewrites the marked strings: a byte 0x80..0xFF
stands for two others (text_dict.h), which may be such pairs themselves. cdc_fmt unpacks while it prints, nothing goes
through RAM. The addresses of the texts get shorter here too (short_addresses).

  pack_text.py IN.s OUT.s            pack (the Makefile does it)
  pack_text.py --dict OUT.h IN.s..   a new dictionary out of the texts there are now: `make text-dict`. The old one keeps
                                     working when texts change, it only fits a little worse.
"""
import re
import sys

MARK = 1
CODES = 128
DEPTH = 12  # the decoder's stack, TEXT_DEPTH in text_dict.h
ESC = {"b": 8, "t": 9, "n": 10, "f": 12, "r": 13, '"': 34, "\\": 92}


def parse(quoted):
    out = bytearray()
    for m in re.finditer(r"\\([0-7]{1,3})|\\(.)|([^\\])", quoted):
        out += bytes([int(m[1], 8)]) if m[1] else bytes([ESC[m[2]]]) if m[2] else m[3].encode()
    return bytes(out)


def strings(lines):
    """(first line, line after, bytes) of every marked literal"""
    i, data = 0, False
    while i < len(lines):
        line = lines[i].strip()
        if line.startswith((".section", ".text", ".data", ".bss")):
            data = ".rodata.str" in line or ".str1." in line  # the literals; tables of numbers may start with \\001 too
        if data and re.match(r'\.(ascii|string)\s+"\\001', line):
            j, s = i, b""
            while m := re.match(r'\s*\.(ascii|string)\s+"(.*)"\s*$', lines[j]):
                s += parse(m[2]) + (b"\0" if m[1] == "string" else b"")
                j += 1
                if s.endswith(b"\0"):
                    break
            assert s[0] == MARK and s.endswith(b"\0") and s.count(0) == 1 and max(s) < 0x80, s
            yield i, j, s[1:-1]
            i = j
        else:
            i += 1


def replace(s, pair, code):
    out, i = [], 0
    while i < len(s):
        if i + 1 < len(s) and (s[i], s[i + 1]) == pair:
            out.append(code)
            i += 2
        else:
            out.append(s[i])
            i += 1
    return out


def make_dict(texts):
    """the pair met most often becomes a code, 128 times over"""
    texts, pairs = [list(t) for t in sorted(texts)], []
    while len(pairs) < CODES:
        count = {}
        for t in texts:
            last = None
            for p in zip(t, t[1:]):
                if p == last:  # "aaa" holds "aa" once
                    last = None
                    continue
                count[p] = count.get(p, 0) + 1
                last = p
        best = max(count, key=lambda p: (count[p], p))
        texts = [replace(t, best, CODES + len(pairs)) for t in texts]
        pairs.append(best)
    return pairs


def expand(code, pairs):
    """what a code stands for, and how deep the decoder's stack goes"""
    if code < CODES:
        return bytes([code]), 0
    a, b = pairs[code - CODES]
    (x, dx), (y, dy) = expand(a, pairs), expand(b, pairs)
    return x + y, max(dx + 1, dy)


def read_dict(path):
    return [(int(a, 16), int(b, 16)) for a, b in re.findall(r"\{0x(\w\w), 0x(\w\w)\}", open(path).read())]


def labels(lines):
    """the names of the marked literals: .LC7"""
    out = set()
    for i, _, _ in strings(lines):
        k = i - 1
        while re.match(r"\.LC\d+:$", lines[k]):
            out.add(lines[k][:-1])
            k -= 1
    return out


def short_addresses(lines, texts):
    """The address of a text: `movw r0, #low half` (4 bytes) for `ldr r0, .L5+8` and a word in the table .L5 (2 + 4). The
    linker script keeps the texts in the first 64 KB, cdc_fmt_packed puts the upper half back. Tables whose own address
    is used by anything but such a load stay as they are."""
    tables, i = {}, 0
    while i < len(lines):
        j = i + 1
        while j < len(lines) and lines[j].startswith("\t.word\t"):
            j += 1
        if j > i + 1 and re.match(r"\.L\d+:$", lines[i]):
            tables[lines[i][:-1]] = (i + 1, j)
        i = j
    load = re.compile(r"\tldr(\w\w)?\t(\w+), (\.L\d+)(?:\+(\d+))?$")
    for line in lines:
        if not load.match(line) and not line.endswith(":"):
            for name in re.findall(r"\.L\d+", line):
                tables.pop(name, None)
    moved, gone = {}, set()  # (table, offset) -> the text or the new offset
    for name, (i, j) in tables.items():
        at = 0
        for k in range(i, j):
            word = lines[k].split("\t")[2]
            if word in texts:
                moved[name, 4 * (k - i)] = word
                gone.add(k)
            else:
                moved[name, 4 * (k - i)] = at
                at += 4
    out = []
    for k, line in enumerate(lines):
        if k in gone:
            continue
        m = load.match(line)
        to = moved.get((m[3], int(m[4] or 0))) if m else None
        if isinstance(to, str):
            line = f"\tmovw{m[1] or ''}\t{m[2]}, #:lower16:{to}"
        elif to is not None:
            line = f"\tldr{m[1] or ''}\t{m[2]}, {m[3]}" + (f"+{to}" if to else "")
        out.append(line)
    return out


def main():
    if sys.argv[1] == "--dict":
        texts = {s for p in sys.argv[3:] for _, _, s in strings(open(p).read().split("\n"))}
        pairs = make_dict(texts)
        assert max(expand(CODES + i, pairs)[1] for i in range(CODES)) <= DEPTH
        out = ["/* Generated by tools/pack_text.py (`make text-dict`): what the bytes 0x80..0xFF of a packed console text stand",
               " * for, two bytes each, which may be such codes again. */", "#pragma once", "#include <stdint.h>", "",
               f"#define TEXT_DEPTH {DEPTH}", "static const uint8_t text_dict[128][2] = {"]
        for i, (a, b) in enumerate(pairs):
            shown = expand(CODES + i, pairs)[0].decode().encode("unicode_escape").decode().replace("*/", "* /")
            out.append(f"    {{0x{a:02X}, 0x{b:02X}}}, /* {CODES + i:02X} {shown} */")
        open(sys.argv[2], "w").write("\n".join(out + ["};"]) + "\n")
        print(f"{len(texts)} texts, {sum(len(t) + 1 for t in texts)} bytes")
        return
    src, dst = sys.argv[1:]
    pairs = read_dict(__file__.rsplit("/", 2)[0] + "/firmware/src/text_dict.h")
    assert len(pairs) == CODES
    lines, done, out = open(src).read().split("\n"), 0, []
    for i, j, s in strings(lines):
        packed = list(s)
        for n, pair in enumerate(pairs):
            packed = replace(packed, pair, CODES + n)
        assert b"".join(expand(c, pairs)[0] for c in packed) == s
        out += lines[done:i] + ['\t.ascii\t"' + "".join(f"\\{c:03o}" for c in packed + [0]) + '"']
        done = j
    open(dst, "w").write("\n".join(short_addresses(out + lines[done:], labels(lines))))


if __name__ == "__main__":
    main()
