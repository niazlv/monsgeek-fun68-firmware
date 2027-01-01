"""Builds firmware/src/predict_tables.h: next-key model of the keyboard's predictor (docs/08-demos.md).

  python3 -I tools/gen_predict.py [CORPUS_DIR] [--price 4]     # needs numpy and cc; ~1.5 min, 5 GB

The keyboard sees physical keys, not letters: the same key is "f" in English and "а" in Russian (ЙЦУКЕН). Symbols:
0 = word boundary (space, digits, punctuation, anything else; runs collapsed), 1..26 = keys A..Z, 27..32 = [ ] ; ' , .
(х ъ ж э б ю in Russian; punctuation = boundary in English).

Trained on text from the internet (CORPUS_DIR, default ~/temp/fun68-firmware/2026-12-30-corpus): OPUS OpenSubtitles
2018 (people talking) and WMT news-crawl 2023 (news), 150 MB of each per language; every 20th line is held out.

The model of a language is a tree of contexts: a node is the last 1..6 symbols, its children add one symbol further
back, and it stores the 4 likeliest next symbols. The longest context of the tree that matches the typing wins.
  - What a node is worth: how much oftener the next key is among its 4 (and is its first, counted once more) than among
    those of the node above it, over the text that no deeper node takes. What it costs: its bits in the stream. A
    subtree stays only if it earns more than PRICE a bit, so every byte in flash is worth about the same.
  - What it stores: the 4 guesses as places in the list its shorter contexts leave (their guesses first, then the
    letters by frequency), mostly small numbers; the guesses are chosen with their price in bits in mind.
  - Stream: the tree depth first, one piece per last symbol; prefix codes for the places (one per place) and for the
    gaps between children (by the depth). Codes and choice depend on each other: ROUNDS passes. After the first gap in
    a node of 2 symbols stands the length of its children in bits: the reader jumps over the ones it does not need.
  - Which layout: log2 P(key | last key in Russian) / P(... in English), 4 levels, 2 bits a pair.
Unlike the hash table before it (31.12, 33 KB) it has no fingerprints to collide and no empty slots.

At the end the firmware's own predict.c is built for this computer and run over the held-out text (predict_host.c).
"""
import glob
import os
import re
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ProcessPoolExecutor

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "firmware", "src", "predict_tables.h")
OUT_WORDS = os.path.join(ROOT, "firmware", "src", "text_tables.h")
SURE = (0.5, 0.7, 0.8)  # how often the 1st guess of a node must be right for level 1, 2, 3
SURE_CODES = ("0", "10", "110", "111")
WORD_ROWS = 300  # pairs of keys that get a row of their own in the word model
WORD_CLIP = 7.0  # bits: the 4 levels of the word model are -7, -7/3, 7/3, 7
CORPUS = os.path.expanduser("~/temp/fun68-firmware/2026-12-30-corpus")
PRICE = 3.4  # millionths of the training keys that must be guessed better for one bit: 3.4 = 7.4 KB, 2.5 = 10 KB
ROUNDS = 8
DEPTH = 6  # longest context, symbols
B = 33
MAX_CODE = 12  # longest prefix code, bits
RU = "йцукенгшщзхъфывапролджэячсмитьбю"
PH = "qwertyuiop[]asdfghjkl;'zxcvbnm,."
EXTRA = "[];',."
SYM = {c: i + 1 for i, c in enumerate("abcdefghijklmnopqrstuvwxyz")}
SYM.update({c: 27 + i for i, c in enumerate(EXTRA)})
RU2SYM = {r: SYM[p] for r, p in zip(RU, PH)}
RU2SYM["ё"] = RU2SYM["е"]
TR = {"en": {ord(c): chr(v) for c, v in SYM.items() if c.isalpha()}, "ru": {ord(c): chr(v) for c, v in RU2SYM.items()}}
LETTERS = {"en": r"[^a-z]+", "ru": r"[^а-яё]+"}


def encode(text, lang):
    # the boundary goes through the same table as the letters: ю is symbol 32 = chr(32), and a later replace of spaces
    # made it a boundary too (until 31.12 the keyboard did not know the letter)
    t = re.sub(LETTERS[lang], " ", text.lower()).translate({**TR[lang], ord(" "): "\0"})
    a = np.frombuffer(t.encode("latin-1"), dtype=np.uint8)
    keep = np.ones(len(a), bool)
    keep[1:] = ~((a[1:] == 0) & (a[:-1] == 0))
    return a[keep]


def load(lang, max_bytes=150_000_000):
    tr, te = [], []
    news = f"news_{lang}.150M.txt" if os.path.exists(os.path.join(CORPUS, f"news_{lang}.150M.txt")) else f"news_{lang}.txt"
    for name in (f"subs_{lang}.txt", news):  # the 150 MB cut is enough: only that much is read
        with open(os.path.join(CORPUS, name), encoding="utf-8", errors="ignore") as f:
            lines = f.read(max_bytes).split("\n")[:-1]
        tr.append("\n".join(l for i, l in enumerate(lines) if i % 20))
        te += lines[::20][:20000]
    return encode(" ".join(tr), lang), encode("\n".join(te), lang), te


def counts(s, k, least):
    """contexts of k symbols seen at least `least` times: their codes, sorted, and how often each symbol followed"""
    code = np.zeros(len(s) - k, np.uint64)
    for j in range(k + 1):
        code = code * B + s[j:len(s) - k + j]
    code.sort()
    first = np.flatnonzero(np.r_[True, code[1:] != code[:-1]])
    seen = np.diff(np.r_[first, len(code)])
    ctx, nxt = code[first] // B, (code[first] % B).astype(np.int64)
    del code
    start = np.flatnonzero(np.r_[True, ctx[1:] != ctx[:-1]])
    keep = np.add.reduceat(seen, start) >= least
    size = np.diff(np.r_[start, len(ctx)])
    row, used = np.repeat(np.cumsum(keep) - 1, size), np.repeat(keep, size)
    m = np.zeros((keep.sum(), B))
    m[row[used], nxt[used]] = seen[used]
    return ctx[start][keep].astype(np.int64), m


def code_lengths(freq):
    """best prefix code of at most MAX_CODE bits whose lengths do not fall with the value: then the number of codes of
    each length describes it completely (token() in predict.c)"""
    blocks = []
    for x in np.asarray(freq, float) + 0.02:  # frequencies made non-increasing: neighbours that rise are averaged
        blocks.append([x, 1])
        while len(blocks) > 1 and blocks[-2][0] * blocks[-1][1] < blocks[-1][0] * blocks[-2][1]:
            total, n = blocks.pop()
            blocks[-1][0] += total
            blocks[-1][1] += n
    f = np.concatenate([np.full(n, total / n) for total, n in blocks])
    items = sorted(((x, (i,)) for i, x in enumerate(f)), key=lambda t: t[0])
    row = []
    for _ in range(MAX_CODE):  # package-merge
        pairs = [(row[i][0] + row[i + 1][0], row[i][1] + row[i + 1][1]) for i in range(0, len(row) - 1, 2)]
        row = sorted(items + pairs, key=lambda t: t[0])
    length = np.zeros(len(f), int)
    for _, values in row[:2 * len(f) - 2]:
        for v in values:
            length[v] += 1
    return np.sort(length)


def codes(lengths):
    out, code = [], 0
    for i, n in enumerate(lengths):
        code <<= n - lengths[i - 1] if i else 0
        out.append(format(code, f"0{n}b"))
        code += 1
    return out


class Tree:
    """levels 0 (the empty context) .. DEPTH; ctx[k]: context codes, newest symbol lowest; up[k]: row of the context
    without its oldest symbol, a level above; seen[k]: next-symbol counts"""

    def __init__(self, s, price):
        self.price = price * 1e-6 * len(s)
        self.ctx, self.up, self.seen = [np.zeros(1, np.int64)], [None], []
        for k in range(1, DEPTH + 1):
            # a node that pays for even 8 bits must be at least this frequent
            ctx, seen = counts(s, k, 1 if k <= 2 else 4 * self.price)
            if k == 1:
                self.seen.append(seen.sum(0, keepdims=True))
                up, ok = np.zeros(len(ctx), np.int64), np.ones(len(ctx), bool)
            else:
                tail = ctx % B ** (k - 1)
                up = np.minimum(np.searchsorted(self.ctx[k - 1], tail), len(self.ctx[k - 1]) - 1)
                ok = self.ctx[k - 1][up] == tail
            self.ctx.append(ctx[ok])
            self.seen.append(seen[ok])
            self.up.append(up[ok])
        self.order = np.argsort(-self.seen[0][0], kind="stable")  # symbols by frequency
        self.place = np.argsort(self.order)

    def places(self, k):
        """per node of level k: where each symbol stands in the list its shorter contexts leave (as in predict.c)"""
        n = len(self.ctx[k])
        score = np.tile(-self.place / 100.0, (n, 1))
        row = self.up[k]
        for level in range(k - 1, -1, -1):
            for r in range(4):
                g = self.guess[level][row, r]
                score[np.arange(n), g] = np.maximum(score[np.arange(n), g], 10 - 0.1 * r - (k - 1 - level))
            if level:
                row = self.up[level][row]
        return np.argsort(np.argsort(-score, axis=1, kind="stable"), axis=1)

    @staticmethod
    def worth(seen, guess):
        r = np.arange(len(seen))
        return seen[r[:, None], guess].sum(1) + seen[r, guess[:, 0]]

    def fit(self):
        self.guess = [np.argsort(-m, axis=1, kind="stable")[:, :4] for m in self.seen]
        self.keep = [np.ones(len(c), bool) for c in self.ctx]
        rank_len = np.tile(np.r_[1.5, 2, 2.5, 3, [4] * 4, [6] * 25], (4, 1))
        links = 6.0  # bits a node costs: how sure it is, its place in the parent's list, the end mark of its own list
        for turn in range(ROUNDS):
            cost, self.rank = [None], [None]
            left = [m.copy() for m in self.seen]  # what no deeper node takes
            if turn:
                for k in range(1, DEPTH + 1):
                    np.subtract.at(left[k - 1], self.up[k][self.keep[k]], self.seen[k][self.keep[k]])
            for k in range(1, DEPTH + 1):  # guesses, from the shortest contexts on: keys won minus their bits
                r, place = np.arange(len(self.ctx[k])), self.places(k)
                guess, rank = np.zeros((len(r), 4), np.int64), np.zeros((len(r), 4), np.int64)
                taken, bits = np.zeros(place.shape, bool), np.zeros(len(r))
                for q in range(4):
                    now = place - sum((place[r, guess[:, z]][:, None] < place).astype(np.int64) for z in range(q))
                    gain = left[k] * (2 if q == 0 else 1) - self.price * rank_len[q][np.clip(now, 0, B - 1)]
                    gain[taken] = -np.inf
                    guess[:, q] = gain.argmax(1)
                    taken[r, guess[:, q]] = True
                    rank[:, q] = now[r, guess[:, q]]
                    bits += rank_len[q][rank[:, q]]
                self.guess[k] = guess
                self.rank.append(rank)
                cost.append(bits)
            below = np.zeros(len(self.ctx[DEPTH]))
            for k in range(DEPTH, 0, -1):  # subtrees, from the longest contexts up: keep what earns its bits
                above = self.guess[k - 1][self.up[k]]
                gain = (self.worth(self.seen[k], self.guess[k]) - self.worth(self.seen[k], above) + below
                        - self.price * (cost[k] + links))
                self.keep[k] = gain > 0 if k > 1 else np.ones(len(gain), bool)
                below = np.zeros(len(self.ctx[k - 1]))
                np.add.at(below, self.up[k][self.keep[k]], gain[self.keep[k]])
            for k in range(2, DEPTH + 1):
                self.keep[k] &= self.keep[k - 1][self.up[k]]
            ranks, gaps = self.usage()
            rank_len = np.array([code_lengths(h) for h in ranks])
            links = sum((h * code_lengths(h)).sum() for h in gaps) / self.nodes() + 1.5
        left = [m.copy() for m in self.seen]
        for k in range(1, DEPTH + 1):
            np.subtract.at(left[k - 1], self.up[k][self.keep[k]], self.seen[k][self.keep[k]])
        self.sure = [None]
        for k in range(1, DEPTH + 1):  # of the keys this node answers for, the share that was its 1st guess
            right = left[k][np.arange(len(left[k])), self.guess[k][:, 0]] / np.maximum(left[k].sum(1), 1)
            self.sure.append(np.searchsorted(SURE, right, side="right"))
        return self

    def nodes(self):
        return sum(int(k.sum()) for k in self.keep[1:])

    def children(self, k):
        """kept nodes of level k + 1 in stream order: (parent's row, own row, gap to the sibling before)"""
        row = np.flatnonzero(self.keep[k + 1])
        up, place = self.up[k + 1][row], self.place[self.ctx[k + 1][row] // B ** k]
        o = np.lexsort((place, up))
        up, place, row = up[o], place[o], row[o]
        same = np.r_[False, up[1:] == up[:-1]]
        return up, row, place - np.where(same, np.r_[0, place[:-1]], -1)

    def usage(self):
        """how often each value of each code is written: 4 places, 3 gap codes (children of levels 1, 2, 3 and on)"""
        ranks, gaps = np.zeros((4, B)), np.zeros((3, B + 1))
        for k in range(1, DEPTH + 1):
            for q in range(4):
                np.add.at(ranks[q], self.rank[k][self.keep[k], q], 1)
            if k < DEPTH:
                np.add.at(gaps[min(k, 3) - 1], self.children(k)[2], 1)
                gaps[min(k, 3) - 1, 0] += self.keep[k].sum()
        return ranks, gaps

    def stream(self, rank_codes, gap_codes, skip_bits):
        """-> the bits as bytes, and at which bit the piece of each last symbol starts; None if skip_bits are too few"""
        kids = [None] + [{} for _ in range(DEPTH)]
        for k in range(1, DEPTH):
            for up, row, gap in zip(*self.children(k)):
                kids[k].setdefault(int(up), []).append((int(row), int(gap)))
        out, longest = [], 0

        def write(k, row):
            nonlocal longest
            out.extend(rank_codes[q][self.rank[k][row, q]] for q in range(4))
            out.append(SURE_CODES[self.sure[k][row]])
            if k < DEPTH:
                skip = None
                for child, gap in kids[k].get(row, ()):
                    out.append(gap_codes[min(k, 3) - 1][gap])
                    if k == 2 and skip is None:
                        skip = len(out)
                        out.append("")
                    write(k + 1, child)
                out.append(gap_codes[min(k, 3) - 1][0])
                if skip is not None:
                    n = sum(map(len, out[skip:]))
                    longest = max(longest, n)
                    out[skip] = format(n, f"0{skip_bits}b")

        start, at, row_of = [], 0, {int(c): i for i, c in enumerate(self.ctx[1])}
        assert len(row_of) in (27, B), "a symbol never seen: predict.c would read a piece that is not there"
        for sym in range(B):
            start.append(at)
            mark = len(out)
            if sym in row_of:
                write(1, row_of[sym])
            at += sum(map(len, out[mark:]))
        if longest >> skip_bits:
            return None
        bits = "".join(out)
        bits += "0" * (-len(bits) % 8)
        assert len(bits) < 65536, "pred_start is 16 bits"
        # token() in predict.c loads 4 bytes at once: 3 spare ones
        return bytes(int(bits[i:i + 8], 2) for i in range(0, len(bits), 8)) + bytes(3), start


def pair_cost(s):
    """-log2 P(next | last) x 16"""
    m = np.zeros((B, B))
    np.add.at(m, (s[:-1], s[1:]), 1)
    p = (m + 1) / (m.sum(1, keepdims=True) + B)
    return np.minimum(255, np.round(-np.log2(p) * 16)), m


def layout_table(en, ru):
    """English cost minus Russian cost of every pair of keys, in 4 levels: level numbers and the levels"""
    (cost_en, seen_en), (cost_ru, seen_ru) = en, ru
    e = np.where(np.arange(B) >= 27, 0, np.arange(B))  # [ ] ; ' , . end a word in English
    diff = cost_en[e][:, e]
    diff[(e[:, None] == 0) & (e == 0)] = 0  # a second boundary costs nothing
    diff = (diff - cost_ru).ravel()
    weight = np.sqrt(seen_en / seen_en.sum() + seen_ru / seen_ru.sum() + 1e-8).ravel()
    level = np.quantile(diff, [0.125, 0.375, 0.625, 0.875])
    for _ in range(60):
        near = np.abs(diff[:, None] - level).argmin(1)
        level = np.array([np.average(diff[near == i], weights=weight[near == i]) for i in range(4)])
    return near, np.round(level).astype(int)


def word_table(en, ru, rows=WORD_ROWS):
    """log2 P(key | the two before it) in Russian minus in English, in 4 levels: which language is this word?
    -> levels after one key [B][B], which pairs of keys have a row of their own [B * B], those rows [rows][B]"""
    def models(c3):
        c2 = c3.sum(0)
        c1 = c2.sum(0)
        p1 = (c1 + 1) / (c1.sum() + B)
        p2 = (c2 + 20 * p1) / (c2.sum(1, keepdims=True) + 20)
        return np.log2(p2), np.log2((c3 + 20 * p2) / (c3.sum(2, keepdims=True) + 20))

    def levels(diff):
        return np.clip(np.round((diff + WORD_CLIP) / (2 * WORD_CLIP / 3)), 0, 3).astype(int)

    e = np.where(np.arange(B) >= 27, 0, np.arange(B))  # [ ] ; ' , . end a word in English
    (en2, en3), (ru2, ru3) = models(en), models(ru)
    two = levels(ru2 - en2[np.ix_(e, e)])
    three = levels(ru3 - en3[np.ix_(e, e, e)])
    seen = en / en.sum() + ru / ru.sum()
    gain = (seen * np.abs(three - two[None])).sum(2).ravel()  # what a pair's own row changes, by how often
    own = np.zeros(B * B, bool)
    own[np.argsort(-gain, kind="stable")[:rows]] = True
    return two, own, three.reshape(B * B, B)[own]


def write_words(two, own, rows):
    def pack(x):
        x = np.asarray(x).ravel()
        return np.r_[x, np.zeros(-len(x) % 4, int)].reshape(-1, 4) @ np.array([1, 4, 16, 64])

    bits = np.r_[own, np.zeros(-len(own) % 32, bool)].reshape(-1, 32)
    before = np.r_[0, bits.sum(1).cumsum()[:-1]]
    parts = [("word_own", "bit (before last * 33 + last): the pair has a row of its own", "uint32_t",
              bits @ (1 << np.arange(32, dtype=np.uint64))),
             ("word_before", "rows before each of those words", "uint16_t", before),
             ("word_two", "[last * 33 + key]: after a pair without a row", "uint8_t", pack(two)),
             ("word_three", "[row * 33 + key]", "uint8_t", pack(rows))]
    with open(OUT_WORDS, "w") as f:
        f.write("/* Generated by tools/gen_predict.py, do not edit. Which language is a word typed in: per key and the two\n"
                " * before it, log2 P(key) in Russian minus in English, 2 bits: 0..3 = -7, -7/3, 7/3, 7. */\n#pragma once\n"
                "#include <stdint.h>\n\n")
        f.write("".join(table(n, c, t, "[]", [v]) for n, c, t, v in parts).rstrip("\n") + "\n")
    return sum(len(v) * {"uint32_t": 4, "uint16_t": 2, "uint8_t": 1}[t] for _, _, t, v in parts)


def own_text(lang):
    """this repo's own text as a second check, on another kind of text"""
    if lang == "ru":
        return "\n".join(open(p, encoding="utf-8").read() for p in sorted(glob.glob(os.path.join(ROOT, "docs", "*.md"))))
    src = "".join(open(p, encoding="utf-8", errors="ignore").read()
                  for p in sorted(glob.glob(os.path.join(ROOT, "firmware", "src", "*.c"))))
    return " ".join(re.findall(r"/\*(.*?)\*/", src, re.S))


def train(lang, price, corpus):
    global CORPUS
    CORPUS, t0 = corpus, time.time()
    tr, te, _ = load(lang)
    tree = Tree(tr, price).fit()
    print(f"{lang}: {len(tr)/1e6:.0f}M keys, {tree.nodes()} contexts, {time.time() - t0:.0f} s", flush=True)
    tree.seen = tree.guess = None
    seen3 = np.zeros(B ** 3, np.int64)
    for at in range(0, len(tr) - 2, 1 << 24):  # in pieces: 8 bytes a key otherwise
        s = tr[at:at + (1 << 24) + 2].astype(np.int64)
        seen3 += np.bincount(s[:-2] * B * B + s[1:-1] * B + s[2:], minlength=B ** 3)
    return tree, pair_cost(tr), te, seen3.reshape(B, B, B).astype(float)


def table(name, comment, kind, dims, rows):
    lines = [f"/* {comment} */", f"static const {kind} {name}{dims} = {{"]
    for r in rows:
        r = [str(int(x)) for x in r]
        flat = len(rows) == 1
        text = [",".join(r[i:i + 28]) for i in range(0, len(r), 28)]
        lines += ["  " + t + "," for t in text] if flat else ["  {" + ",\n   ".join(text) + "},"]
    return "\n".join(lines + ["};", "", ""])


def check(held):
    """the firmware's predict.c over the held-out text and over this repo's own"""
    with tempfile.TemporaryDirectory() as d:
        exe = os.path.join(d, "predict_host")
        subprocess.run(["cc", "-O2", "-I" + os.path.join(ROOT, "firmware", "src"), "-o", exe,
                        os.path.join(ROOT, "tools", "predict_host.c"),
                        os.path.join(ROOT, "firmware", "src", "predict.c")], check=True)
        out = []
        for name, texts in (("held-out internet text", held),
                            ("this repo's comments / docs", [encode(own_text(lang), lang) for lang in ("en", "ru")])):
            files = [os.path.join(d, f"{lang}.sym") for lang in ("en", "ru")]
            for path, text in zip(files, texts):
                text.tofile(path)
            r = subprocess.run([exe] + files, check=True, capture_output=True, text=True).stdout.splitlines()
            out.append(name + ", share of keys that were the 1st guess, among the first 2, 3, 4:")
            out += ["  " + x.split(";")[0] for x in r[:2]]
            out += r[2:] if texts is held else []
        return out


def write(trees, layout, report):
    """-> bytes in the image"""
    usage = [t.usage() for t in trees]
    rank_len = [code_lengths(usage[0][0][q] + usage[1][0][q]) for q in range(4)]  # the two languages share the codes
    gap_len = [code_lengths(usage[0][1][q] + usage[1][1][q]) for q in range(3)]
    for skip_bits in range(6, 17):
        streams = [t.stream([codes(x) for x in rank_len], [codes(x) for x in gap_len], skip_bits) for t in trees]
        if all(streams):
            break
    per_len = lambda lengths: np.bincount(lengths, minlength=MAX_CODE + 1)[1:]
    near, level = layout
    near = np.r_[near, np.zeros(-len(near) % 4, int)].reshape(-1, 4)
    u8, u16, codes_dim = "uint8_t", "uint16_t", f"[{MAX_CODE}]"
    parts = [
        table("pred_order", "[language]: the symbols, the most frequent first", u8, "[2][PRED_SYMS]",
              [t.order for t in trees]),
        table("pred_rank_codes", "[which of the 4 guesses][code length - 1]: how many codes; value = place in the list",
              u8, "[4]" + codes_dim, [per_len(x) for x in rank_len]),
        table("pred_gap_codes", "[children of level 1, 2, 3 and on][code length - 1]: how many codes; value = steps\n"
              " * along pred_order to the next child, 0 = no more", u8, "[3]" + codes_dim,
              [per_len(x) for x in gap_len]),
        table("pred_start", "[language][last symbol]: at which bit its part of the tree starts", u16, "[2][PRED_SYMS]",
              [t[1] for t in streams]),
        table("pred_bits_en", "the trees: node = 4 places, how sure (0, 10, 110, 111), then gap + node per child, then 0; after the first gap in\n"
              " * a node of 2 symbols, PRED_SKIP_BITS bits: how many more its children take", u8, "[]",
              [streams[0][0]]),
        table("pred_bits_ru", "Russian", u8, "[]", [streams[1][0]]),
        "static const uint8_t *const pred_bits[2] = {pred_bits_en, pred_bits_ru};\n\n",
        table("pred_llr", "[last * PRED_SYMS + key], 2 bits each: which level", u8, "[]",
              [near @ np.array([1, 4, 16, 64])]),
        table("pred_llr_level", "log2 P(key | last) in Russian minus in English, x 16", "int16_t", "[4]", [level]),
    ]
    size = 2 * B + 7 * MAX_CODE + 4 * B + sum(len(s[0]) for s in streams) + 8 + len(near) + 8
    with open(OUT, "w") as f:
        f.write("/* Generated by tools/gen_predict.py (explained there), do not edit. Next-key model over\n"
                " * physical keys: symbol 0 = word boundary, 1..26 = keys A..Z, 27..32 = [ ] ; ' , . ; language\n"
                f" * 0 = English, 1 = Russian. Contexts: {trees[0].nodes()} + {trees[1].nodes()}, {size} bytes.\n"
                " * Trained on OPUS OpenSubtitles 2018 + WMT news-crawl 2023 (150 MB of each per language).\n"
                " * Measured with predict.c itself (tools/predict_host.c):\n")
        f.writelines(f" *   {line}\n" for line in report)
        f.write(f" */\n#pragma once\n#include <stdint.h>\n\n#define PRED_SYMS {B}\n#define PRED_DEPTH {DEPTH}\n"
                f"#define PRED_SKIP_BITS {skip_bits}\n\n")
        f.write("".join(parts).rstrip("\n") + "\n")
    return size


def main():
    global CORPUS
    price, args = PRICE, sys.argv[1:]
    if "--price" in args:
        i = args.index("--price")
        price = float(args[i + 1])
        del args[i:i + 2]
    if args:
        CORPUS = args[0]
    with ProcessPoolExecutor(2) as pool:
        trees, costs, held, seen3 = zip(*pool.map(train, ("en", "ru"), (price, price), (CORPUS, CORPUS)))
    layout = layout_table(*costs)
    write(trees, layout, ["(not measured yet)"])
    report = check(held)
    size = write(trees, layout, report)
    print("\n".join(report))
    print("wrote", os.path.relpath(OUT, ROOT), "; in the image:", size, "bytes")
    print("wrote", os.path.relpath(OUT_WORDS, ROOT), "; in the image:", write_words(*word_table(*seen3)), "bytes")


if __name__ == "__main__":
    sys.exit(main())
