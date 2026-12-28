#!/usr/bin/env python3
"""Pack OBJ poses + textures into kratos.nwm.  Needs: pip install pillow
  python obj2nwm.py --idle idle.obj [--run r0.obj r1.obj] [--air a.obj] [--attack x0.obj] [--turn 180]
All OBJ files must be poses of the same mesh (same faces, same order)."""
import argparse, math, os, struct, sys
from PIL import Image

def read_mtl(path):
    out, name = {}, None
    if os.path.exists(path):
        for line in open(path, errors="replace"):
            p = line.split(maxsplit=1)
            if len(p) < 2: continue
            if p[0] == "newmtl": name = p[1].strip()
            elif p[0] == "map_Kd": out[name] = os.path.join(os.path.dirname(path), p[1].strip())
    return out

def read_obj(path):
    v, vt, tris, mats, cur = [], [], [], {}, None
    for line in open(path, errors="replace"):
        p = line.split()
        if not p: continue
        if p[0] == "v": v.append(tuple(map(float, p[1:4])))
        elif p[0] == "vt": vt.append((float(p[1]), float(p[2])))
        elif p[0] == "mtllib": mats.update(read_mtl(os.path.join(os.path.dirname(path), line.split(maxsplit=1)[1].strip())))
        elif p[0] == "usemtl": cur = line.split(maxsplit=1)[1].strip()
        elif p[0] == "f":
            c = []
            for tok in p[1:]:
                a = tok.split("/")
                i = int(a[0]); i = i - 1 if i > 0 else len(v) + i
                t = None
                if len(a) > 1 and a[1]:
                    t = int(a[1]); t = t - 1 if t > 0 else len(vt) + t
                c.append((i, t))
            for n in range(1, len(c) - 1):
                tris.append((cur, (c[0], c[n], c[n + 1])))
    return v, vt, tris, mats

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--idle", nargs="+", required=True)
    for n in ("run", "air", "attack"): ap.add_argument("--" + n, nargs="+", default=[])
    ap.add_argument("--turn", type=float, default=0)
    ap.add_argument("-o", "--out", default="kratos.nwm")
    a = ap.parse_args()
    _, vt, tris, mats = read_obj(a.idle[0])
    n = len(tris) * 3
    if not 0 < n <= 24000: sys.exit(f"{len(tris)} triangles; the limit is 8000 (decimate in Blender)")

    names = sorted({m for m, _ in tris}, key=str)
    cols = 1
    while cols * cols < len(names): cols *= 2
    size = 1024; cell = size // cols
    atlas = Image.new("RGBA", (size, size), (200, 200, 200, 255))
    for i, m in enumerate(names):
        if m in mats and os.path.exists(mats[m]):
            atlas.paste(Image.open(mats[m]).convert("RGBA").resize((cell, cell)), ((i % cols) * cell, (i // cols) * cell))
        else: print(f"warning: no texture for material {m}")

    uv = []
    for m, c in tris:
        t = [vt[j] if j is not None else (0, 0) for _, j in c]
        bu, bv = math.floor(min(x for x, _ in t)), math.floor(min(y for _, y in t))
        i = names.index(m)
        for u, w in t:
            u, w = min(max(u - bu, 0), 1), min(max(w - bv, 0), 1)
            uv += [(i % cols + u) / cols, (i // cols + 1 - w) / cols]

    clips = [a.idle, a.run, a.air, a.attack]
    base = [read_obj(a.idle[0])[0][j] for _, c in tris for j, _ in c]
    low = min(p[1] for p in base); height = max(p[1] for p in base) - low
    cx = (min(p[0] for p in base) + max(p[0] for p in base)) / 2
    cz = (min(p[2] for p in base) + max(p[2] for p in base)) / 2
    s, co = math.sin(math.radians(a.turn)), math.cos(math.radians(a.turn))
    frames = []
    for clip in clips:
        for f in clip:
            v, _, t2, _ = read_obj(f)
            if len(t2) != len(tris): sys.exit(f"{f}: not the same mesh as {a.idle[0]}")
            for _, c in t2:
                for j, _ in c:
                    x, y, z = (v[j][0] - cx) / height, (v[j][1] - low) / height, (v[j][2] - cz) / height
                    frames += [x * co + z * s, y, z * co - x * s]
    r, g, b, al = atlas.split()
    with open(a.out, "wb") as o:
        o.write(b"NWM1" + struct.pack("<7I", n, *(len(c) for c in clips), size, size))
        o.write(Image.merge("RGBA", (al, b, g, r)).tobytes())
        o.write(struct.pack(f"<{len(uv)}f", *uv))
        o.write(struct.pack(f"<{len(frames)}f", *frames))
    print(f"{a.out}: {len(tris)} triangles, {sum(map(len, clips))} frames")

main()
