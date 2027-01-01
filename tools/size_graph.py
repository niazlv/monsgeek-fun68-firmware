#!/usr/bin/env python3
"""What the image is made of and who calls whom: every function, table and text with its size, the calls with the source
line they are made from, the functions the compiler put inside others.

    make size-map          (in firmware/: builds, runs this and size_graph_page.py)

Every byte of the image is in exactly one node: a text belongs to the function that prints it (texts of several functions are counted apart)."""
import argparse
import bisect
import collections
import json
import os
import re
import struct

from elftools.elf.elffile import ELFFile

BASE = 0x08005000


def short(path):
    p = path.replace("\\", "/")
    for a, b in (("lib/tinyusb/src/", "tinyusb/"), ("examples/08_wireless/", ""), ("src/", "")):
        if a in p:
            return b + p.split(a)[-1]
    return os.path.basename(p)


def map_owners(path, stored):
    """address -> object file, from the linker map"""
    out, name = [], None
    text = open(path).read()
    text = text[text.index("Linker script and memory map"):]
    for m in re.finditer(r"^ (\.[\w.$]+|COMMON)?\s+(0x[0-9a-f]+)\s+(0x[0-9a-f]+) (\S.*)$", text, re.M):
        a, n, f = stored(int(m[2], 16)), int(m[3], 16), m[4]
        if n and BASE <= a < 0x08040000:
            m2 = re.search(r"\(([\w.-]+)\.o\)$", f)
            if m2:
                f = "libgcc/" + m2[1] if "libgcc" in f else "libc/" + m2[1]
            elif "/tusb/" in f:
                f = "tinyusb/" + f.split("/tusb/")[1][:-2] + ".c"
            elif "/main/" in f:
                f = "main.c"
            else:
                f = os.path.basename(f)[:-2] + ".c"
            out.append((a, n, f))
    return sorted(out)


def die_name(d):
    for _ in range(4):
        if "DW_AT_name" in d.attributes:
            return d.attributes["DW_AT_name"].value.decode()
        for k in ("DW_AT_abstract_origin", "DW_AT_specification"):
            if k in d.attributes:
                d = d.get_DIE_from_attribute(k)
                break
        else:
            return "?"
    return "?"


def die_ranges(d, cu, rl):
    a = d.attributes
    if "DW_AT_low_pc" in a and "DW_AT_high_pc" in a:
        lo, hi = a["DW_AT_low_pc"].value, a["DW_AT_high_pc"]
        return [(lo, lo + hi.value if hi.form != "DW_FORM_addr" else hi.value)]
    if "DW_AT_ranges" in a:
        base = cu.get_top_DIE().attributes.get("DW_AT_low_pc")
        base, out = base.value if base else 0, []
        for r in rl.get_range_list_at_offset(a["DW_AT_ranges"].value):
            if type(r).__name__ == "BaseAddressEntry":
                base = r.base_address
            else:
                out.append((base + r.begin_offset, base + r.end_offset))
        return out
    return []


COMMANDS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../firmware/examples/08_wireless/main.c")
PART = 100  # an inlined function this large is a node of its own


def command_of_line():
    """line of main.c inside command() -> the console command it serves"""
    src, out, cur = open(COMMANDS).read().split("\n"), {}, None
    first = next(i for i, l in enumerate(src) if l.startswith("static void command("))
    for i in range(first, len(src)):
        m = re.match(r'    (?:\} else )?if \(.*?str(?:n)?cmp\(line, "([^" ]+)|    (?:\} else )?if \(.*?args_of\(line, "([^" ]+)', src[i])
        if m:
            cur = m[1] or m[2]
        out[i + 1] = cur
        if src[i] == "}":
            return out


def analyse(elf, map_path):
    e = ELFFile(open(elf, "rb"))
    image = bytearray(b"\xff" * 0x40000)
    end = BASE
    for s in e.iter_segments():
        if s["p_type"] == "PT_LOAD" and s["p_filesz"]:
            a = s["p_paddr"] - 0x08000000
            image[a:a + s["p_filesz"]] = s.data()
    for s in e.iter_sections():
        if s.name in (".app_header", ".isr_vector", ".text"):
            end = max(end, s["sh_addr"] + s["sh_size"])
    data = e.get_section_by_name(".data")
    word = lambda a: struct.unpack_from("<I", image, a - 0x08000000)[0]
    # functions that run from RAM (FROM_RAM in cold.h) are met here under the address they are stored at
    load = next(s["st_value"] for s in e.get_section_by_name(".symtab").iter_symbols() if s.name == "_sidata")
    stored = lambda a: a - data["sh_addr"] + load if data["sh_addr"] <= a < data["sh_addr"] + data["sh_size"] else a
    limit = load + data["sh_size"]
    owners = map_owners(map_path, stored)
    starts = [x[0] for x in owners]

    def owner(a):
        i = bisect.bisect_right(starts, a) - 1
        return owners[i][2] if i >= 0 and a < owners[i][0] + owners[i][1] else None

    # ---- nodes with symbols
    syms, ram = {}, []
    for s in e.get_section_by_name(".symtab").iter_symbols():
        t, a, n = s["st_info"]["type"], s["st_value"], s["st_size"]
        if t == "STT_FUNC" and BASE <= stored(a) < limit:
            a = stored(a & ~1)
            if a not in syms or (n, s["st_info"]["bind"] == "STB_GLOBAL") > (syms[a]["n"], False):
                old = syms.get(a, {}).get("also", [])
                syms[a] = {"name": s.name, "a": a, "n": n, "kind": "fn", "also": old}
            elif s.name not in (syms[a]["name"], "$t"):
                syms[a]["also"].append(s.name)
        elif t == "STT_OBJECT" and n and BASE <= a < end:
            syms.setdefault(a, {"name": s.name, "a": a, "n": n, "kind": "table", "also": []})
        elif t == "STT_OBJECT" and n and 0x20000000 <= a < 0x20020000:
            ram.append((a, n, s.name))
    order = sorted(syms)
    if BASE in syms:
        syms[BASE]["n"] = 512  # the header page of the bootloader: 16 bytes of name, the rest empty
    # functions written in assembly have no size: up to the next one
    for i, a in enumerate(order):
        if syms[a]["n"] == 0:
            nxt = order[i + 1] if i + 1 < len(order) else end
            i2 = bisect.bisect_right(starts, a) - 1
            syms[a]["n"] = min(nxt, owners[i2][0] + owners[i2][1]) - a if i2 >= 0 else 0
    ram.sort()

    def node_at(a):
        i = bisect.bisect_right(order, a) - 1
        return order[i] if i >= 0 and a < order[i] + max(syms[order[i]]["n"], 1) else None

    def jump(a):
        """the function a jump to this address ends in: past the linker's bridge between flash and RAM"""
        n = node_at(stored(a & ~1))
        if n is not None and syms[n]["name"].endswith("_veneer"):
            n = node_at(stored(word(n + 4) & ~1))  # ldr pc, [pc]; the address
        return n

    # ---- where in the source an address is, and what was put inside what
    dw = e.get_dwarf_info(relocate_dwarf_sections=False)  # linked already
    outer = []  # the line of the function itself a byte belongs to, whatever was put inside
    lines, inl = [], collections.defaultdict(lambda: [0, 0])
    file_of, decl = {}, {}
    rl = dw.range_lists()
    for cu in dw.iter_CUs():
        lp = dw.line_program_for_CU(cu)
        fe, dirs = lp["file_entry"], lp["include_directory"]
        names = [short((dirs[f.dir_index - 1].decode() + "/" if f.dir_index else "") + f.name.decode()) for f in fe]
        prev = None
        for en in lp.get_entries():
            st = en.state
            if st is None:
                continue
            if prev and prev[0] < st.address and BASE <= stored(prev[0]) < limit:
                lines.append((stored(prev[0]), stored(prev[0]) + st.address - prev[0], prev[1], prev[2]))
            prev = None if st.end_sequence else (st.address, names[st.file - 1], st.line)
        top = cu.get_top_DIE()
        ranges = lambda d: [(stored(a), stored(a) + b - a) for a, b in die_ranges(d, cu, rl)]

        def walk(d, fn, depth=0):
            for c in d.iter_children():
                if c.tag == "DW_TAG_subprogram":
                    r = [x for x in ranges(c) if BASE <= x[0] < limit]
                    if "DW_AT_decl_file" in c.attributes:
                        decl[die_name(c)] = (names[c.attributes["DW_AT_decl_file"].value - 1], c.attributes["DW_AT_decl_line"].value)
                    walk(c, node_at(r[0][0]) if r else None)
                elif c.tag == "DW_TAG_inlined_subroutine" and fn is not None:
                    r = ranges(c)
                    n = sum(b - a for a, b in r)
                    if depth == 0:
                        outer.extend((a, b, c.attributes["DW_AT_call_line"].value, die_name(c)) for a, b in r)
                    if n:
                        k = inl[(fn, die_name(c))]
                        k[0] += n
                        k[1] += 1
                    walk(c, fn, depth + 1)
                elif c.has_children:
                    walk(c, fn, depth)
        walk(top, None)
    lines.sort()
    lstart = [x[0] for x in lines]

    def where(a):
        i = bisect.bisect_right(lstart, a) - 1
        return (lines[i][2], lines[i][3]) if i >= 0 and a < lines[i][1] else (None, 0)

    # ---- the parts of big functions: console commands of command(), the large functions put inside others
    line_at, part_at = {}, {}
    inlined = collections.Counter()
    for a, b, l, name in outer:
        inlined[(node_at(a), name)] += b - a
        for x in range(a, b, 2):
            line_at[x] = l
    cmds = command_of_line()
    console = next((a for a in order if syms[a]["name"] == "command"), None)
    for a, b, l, name in outer:
        n = node_at(a)
        if n != console and inlined[(n, name)] >= PART:
            for x in range(a, b, 2):
                part_at[x] = f"{n}/{name}"
    if console:
        for a, b, f, l in lines:
            if node_at(a) == console:
                for x in range(a, b, 2):
                    c = cmds.get(line_at.get(x, l))
                    if c:
                        part_at[x] = f"{console}/{c}"
    # who loads the word at an address: `ldr rX, [pc, #..]`
    loads = collections.defaultdict(list)
    for a in order:
        if syms[a]["kind"] != "fn":
            continue
        for x in range(a, a + syms[a]["n"] - 1, 2):
            h, = struct.unpack_from("<H", image, x - 0x08000000)
            if h >> 11 == 9:
                loads[(x + 4 & ~3) + (h & 0xFF) * 4].append(x)
            elif h == 0xF8DF:
                loads[(x + 4 & ~3) + (struct.unpack_from("<H", image, x + 2 - 0x08000000)[0] & 0xFFF)].append(x)

    def users(a):
        """[(node or part, address of the instruction)] for a relocation at a"""
        n = node_at(a)
        if n is None:
            return []
        at = [x for x in loads.get(a, ()) if node_at(x) == n] or [a]
        return [(part_at.get(x, n), x) for x in at]

    # ---- links: calls and jumps as the instructions have them, addresses as the relocations have them
    edges = collections.defaultdict(list)
    texts = collections.defaultdict(set)
    for name in (".rel.text", ".rel.isr_vector", ".rel.data"):
        for r in e.get_section_by_name(name).iter_relocations():
            at, t = r["r_offset"], r["r_info_type"]
            a = stored(at)
            if node_at(a) is None:
                continue
            if t in (10, 30):  # THM_CALL, THM_JUMP24
                h1, h2 = struct.unpack_from("<HH", image, a - 0x08000000)
                s, j1, j2 = h1 >> 10 & 1, h2 >> 13 & 1, h2 >> 11 & 1
                off = s << 24 | (1 ^ j1 ^ s) << 23 | (1 ^ j2 ^ s) << 22 | (h1 & 0x3FF) << 12 | (h2 & 0x7FF) << 1
                dst = jump(at + 4 + off - (s << 25))
                src = part_at.get(a, node_at(a))
                if dst is not None and dst != node_at(a):
                    edges[(src, dst, "call")].append(where(a))
            elif t == 47:  # THM_MOVW_ABS_NC: a packed text by the low half of its address (tools/pack_text.py)
                h1, h2 = struct.unpack_from("<HH", image, a - 0x08000000)
                v = 0x08000000 | (h1 & 15) << 12 | (h1 >> 10 & 1) << 11 | (h2 >> 12 & 7) << 8 | h2 & 0xFF
                texts[v].add(part_at.get(a, node_at(a)))
            elif t == 2:  # ABS32
                v = word(a)
                f = jump(v)
                if f is not None and syms[f]["kind"] == "fn" or BASE <= v < end:
                    dst = f if f is not None and syms[f]["kind"] == "fn" else node_at(v)
                    for src, x in users(a):
                        if dst is None:
                            texts[v].add(src)
                        elif dst != node_at(a):
                            edges[(src, dst, "address" if syms[dst]["kind"] == "fn" else "table")].append(where(x))
                elif 0x20000000 <= v < 0x20020000:
                    i = bisect.bisect_right([x[0] for x in ram], v) - 1
                    if i >= 0 and v < ram[i][0] + ram[i][1]:
                        for src, x in users(a):
                            edges[(src, "ram:" + ram[i][2], "ram")].append(where(x))
    # the functions in RAM share a section: the assembler resolved the jumps between them and left no relocation
    for a in order:
        for x in range(a, a + syms[a]["n"] - 1, 2) if a >= end and syms[a]["kind"] == "fn" else ():
            h, = struct.unpack_from("<H", image, x - 0x08000000)
            if h >> 11 == 28:  # B.N
                dst = x + 4 + ((h & 0x7FF) - ((h & 0x400) << 1)) * 2
                if dst >= end and dst != a and dst in syms:
                    edges[(a, dst, "call")].append(where(x))
    # ---- what has no symbol: the texts between the tables, the padding
    left, p = [], BASE + 0x400
    for a in order:
        if a >= end:
            break
        if a > p:
            left.append((p, a))
        p = max(p, a + syms[a]["n"])
    if p < end:
        left.append((p, end))
    pad = 0
    text_n = collections.Counter()
    shared = collections.Counter()
    shown = collections.defaultdict(list)
    for a, b in left:
        cuts = sorted({v for v in texts if a <= v < b} | {a, b})
        for x, y in zip(cuts, cuts[1:]):
            raw = bytes(image[x - 0x08000000:y - 0x08000000])
            who = texts.get(x, set())
            if not who and not raw.strip(b"\0\xbf\x00"):
                pad += y - x
            elif len(who) == 1:
                u, = who
                text_n[u] += y - x
                shown[u].append(y - x)
            elif who:
                shared[tuple(sorted(map(str, who)))] += y - x
            else:
                pad += y - x
    nodes = []
    size = collections.Counter()
    for x, k in part_at.items():
        size[k] += 2
    for a in order:
        s = syms[a]
        parts = [k for k in size if k.startswith(f"{a}/")]
        ln = decl.get(s["name"].split(".")[0], (None, 0))[1] if s["kind"] == "fn" else 0
        to = word(a + 4) & ~1 if s["name"].endswith("_veneer") else a  # a bridge belongs to what it leads to
        nodes.append({"id": a, "name": s["name"], "file": owner(stored(to)) or "?", "kind": s["kind"], "line": ln, "text": text_n[a],
                      "size": s["n"] - sum(size[k] for k in parts),
                      "inside": sorted(([k[1], v[0]] for k, v in inl.items() if k[0] == a), key=lambda x: -x[1])})
        for k in parts:
            name = k.split("/", 1)[1]
            nodes.append({"id": k, "name": name, "file": owner(a), "kind": "command" if a == console else "inlined", "of": a,
                          "size": size[k], "text": text_n[k], "line": decl.get(name, (None, 0))[1] if a != console else 0, "inside": []})
            edges[(a, k, "inside")].append((None, 0))
    used = collections.defaultdict(list)
    size_of = {n: s for _, s, n in ram}
    for (a, b, k), v in edges.items():
        if k == "ram":
            used[a].append([b[4:], size_of[b[4:]]])
    for n in nodes:
        n["ram"] = sorted(used.get(n["id"], []), key=lambda x: -x[1])
    values = data["sh_size"] - sum(syms[a]["n"] for a in order if a >= end)
    res = {"image": end - BASE + data["sh_size"], "pad": pad, "data": values, "nodes": nodes,
           "shared": [[list(k), v] for k, v in shared.items()], "ram_total": sum(x[1] for x in ram),
           "edges": [[a, b, k, len(v), sorted({f"{f}:{l}" for f, l in v if f})] for (a, b, k), v in edges.items() if k != "ram"]}
    res["counted"] = sum(n["size"] + n["text"] for n in nodes) + pad + sum(shared.values()) + values
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("elf")
    ap.add_argument("map")
    ap.add_argument("--tables", nargs=2, metavar=("ELF", "MAP"),
                    help="the same built with -fno-section-anchors: there the code names every table and variable it uses, "
                         "here it reaches them from the first one of the file")
    ap.add_argument("-o", default="graph.json")
    o = ap.parse_args()
    g = analyse(o.elf, o.map)
    if o.tables:
        h = analyse(*o.tables)
        key = lambda n: (n["file"], str(n["name"]).split(".")[0], n["kind"])
        mine, theirs = collections.defaultdict(list), {n["id"]: n for n in h["nodes"]}
        for n in g["nodes"]:
            mine[key(n)].append(n)
        g["edges"] = [e for e in g["edges"] if e[2] != "table"]
        for a, b, k, n, w in h["edges"]:
            if k == "table":
                x, y = mine.get(key(theirs[a])), mine.get(key(theirs[b]))
                y = y and next((t for t in y if t["name"] == theirs[b]["name"]), y[0])
                if x and y:
                    g["edges"].append([x[0]["id"], y["id"], k, n, w])
        for n in h["nodes"]:
            for x in mine.get(key(n), []):
                x["ram"] = n["ram"]
    print(f"{len(g['nodes'])} nodes, {len(g['edges'])} links, {g['counted']} of {g['image']} bytes")
    json.dump(g, open(o.o, "w"))


if __name__ == "__main__":
    main()
