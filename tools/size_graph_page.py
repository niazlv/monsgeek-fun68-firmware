#!/usr/bin/env python3
"""The map of the image as a page: a graph one can walk, the tree of sizes, what may still be cut.

    python3 tools/size_graph_page.py graph.json map.html      (graph.json: tools/size_graph.py; needs node for the layout)

Names, groups and descriptions: size_graph_ru.txt; the page itself: size_graph.html."""
import json
import math
import os
import random
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
COLORS = {"keys": "#338ced", "console": "#e76624", "usb": "#00a888", "light": "#d28e05", "text": "#e24d8b",
          "conf": "#0aac23", "radio": "#9887ef", "base": "#8b8b93"}


def main():
    g = json.load(open(sys.argv[1]))
    part, groups, files, what, ideas = None, [], {}, {}, []
    for l in open(os.path.join(HERE, "size_graph_ru.txt")).read().split("\n"):
        if l.startswith("@"):
            part = l[1:]
        elif l and not l.startswith("#"):
            f = l.split("|")
            if part == "group":
                groups.append((f[0], f[1], f[2].split()))
            elif part == "file":
                files[f[0]] = f[1]
            elif part == "node":
                what[f[0]] = f[1]
            elif part == "ideas" and not f[0].isdigit():
                ideas.append({"name": f[1], "what": f[2], "c": f[3], "list": []})
            elif part == "ideas":
                n = int(f[0])
                show = f[4].strip() if len(f) > 4 else ("≈ " if ideas[-1]["name"].startswith("Оценка") else "") + f"−{n:,} б".replace(",", "\u202f")
                ideas[-1]["list"].append({"n": n, "t": f[1], "d": f[2], "at": f[3], "show": show})
    for n in g["nodes"]:
        if n["file"].startswith("lib"):
            n["file"] = "libc, libgcc"
    names = sorted({n["file"] for n in g["nodes"]})
    group = lambda f: next(i for i, x in enumerate(groups) if any(f == p or not p.endswith(".c") and f.startswith(p) for p in x[2]))
    index = {n["id"]: i for i, n in enumerate(g["nodes"])}
    edges = [[index[a], index[b], k, c, w] for a, b, k, c, w in g["edges"] if a in index and b in index]
    # what hangs on a node alone: the bytes nothing else would need without it
    out = [[] for _ in index]
    into = [0] * len(index)
    for a, b, *_ in edges:
        out[a].append(b)
        into[b] += 1
    size = [n["size"] + n["text"] for n in g["nodes"]]
    roots = [i for i in range(len(size)) if not into[i] or g["nodes"][i]["name"] == "vector_table"]

    def reach(without):
        seen, todo = {without}, [r for r in roots if r != without]
        seen.update(todo)
        while todo:
            for m in out[todo.pop()]:
                if m not in seen:
                    seen.add(m)
                    todo.append(m)
        return seen

    whole = reach(-1)
    nodes = []
    r = random.Random(4)
    for i, n in enumerate(g["nodes"]):
        base = n["name"].split(".")[0]
        text = what.get(f"{n['file']}:{base}") or what.get(n["name"]) or what.get(base) or ""
        gr, fi = group(n["file"]), names.index(n["file"])
        t, u = 2 * math.pi * gr / len(groups), 2 * math.pi * fi / 7
        nodes.append({"name": base if ".part" in n["name"] or ".constprop" in n["name"] or ".isra" in n["name"] or re.search(r"\.\d+$", n["name"]) else n["name"],
                      "kind": n["kind"], "f": fi, "size": n["size"], "text": n["text"], "line": n["line"], "what": text,
                      "inside": [x for x in n["inside"] if x[1] >= 12][:14] if n["name"] not in ("command",) else [], "ram": n["ram"],
                      "keep": sum(size[j] for j in whole - reach(i)) if out[i] and i in whole else 0,
                      "x": 420 * math.cos(t) + 90 * math.cos(u) + r.uniform(-40, 40), "y": 380 * math.sin(t) + 90 * math.sin(u) + r.uniform(-40, 40)})
        if "of" in n:
            nodes[-1]["of"] = index[n["of"]]
    for s in ideas:
        for x in s["list"]:
            at = x.pop("at")
            if at:
                x["node"] = next(i for i, n in enumerate(nodes) if n["name"] == at)
    data = {"image": g["image"], "limit": 143360, "rest": g["pad"] + g["data"] + sum(v for _, v in g["shared"]),
            "groups": [{"name": x[1], "c": COLORS[x[0]]} for x in groups],
            "files": [{"name": f, "g": group(f), "what": files.get(f, "Стандартная библиотека: память, строки, деление")} for f in names],
            "nodes": nodes, "edges": edges, "ideas": ideas}
    page = open(os.path.join(HERE, "size_graph.html")).read()
    sim = re.search(r'<script id="sim">(.*?)</script>', page, re.S)[1]
    js = sim + """
const D=JSON.parse(require('fs').readFileSync(0)),N=D.nodes;
for(const n of N){n.r=Math.max(2.2,Math.sqrt(n.size+n.text)*.42);n.home=n.f;n.vx=n.vy=0}
const L=links(N,D.edges),H=D.files.map(()=>({}));for(let a=1,i=0;i<700;i++,a*=.993)step(N,L,a,H);
const F=D.files.map((f,i)=>{const o=N.filter(n=>n.f==i),t=o.reduce((s,n)=>s+n.size+n.text,0);return{home:f.g,r:Math.max(5,Math.sqrt(t)*.3),vx:0,vy:0,x:o.reduce((s,n)=>s+n.x,0)/o.length,y:o.reduce((s,n)=>s+n.y,0)/o.length}});
const q=new Map;D.edges.forEach(([a,b])=>{a=N[a].f;b=N[b].f;if(a!=b)q.set(a+'>'+b,[a,b,'call'])});
const M=links(F,[...q.values()]);M.forEach(l=>l.len=60+l.s.r+l.t.r);const J=D.groups.map(()=>({}));for(let a=1,i=0;i<600;i++,a*=.992)step(F,M,a,J);
const p=n=>[+n.x.toFixed(1),+n.y.toFixed(1)];console.log(JSON.stringify([N.map(p),F.map(p)]))"""
    got = subprocess.run(["node", "-e", js], input=json.dumps(data), capture_output=True, text=True, check=True).stdout
    a, b = json.loads(got)
    for n, (x, y) in zip(nodes, a):
        n["x"], n["y"] = x, y
    for f, (x, y) in zip(data["files"], b):
        f["x"], f["y"] = x, y
    text = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("</", "<\\/")
    open(sys.argv[2], "w").write(page.replace("/*DATA*/", text))
    bare = sorted((n for n in nodes if not n["what"] and n["size"] + n["text"] >= 100), key=lambda n: -n["size"])
    print(f"{len(nodes)} nodes, {len(edges)} links; without a description, 100 bytes and up: " +
          ", ".join(f"{names[n['f']].split('/')[-1]}:{n['name']}" for n in bare))


if __name__ == "__main__":
    main()
