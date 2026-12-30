#!/usr/bin/env python3
"""Pack CJ from your own GTA San Andreas (PS2) files into cj.bin for the CJ mod.

  python cj2nwm.py <folder with player.img and ped.ifp> [-o cj.bin]

Needs only Python 3 and numpy. The output holds game data: keep it private, never commit it."""
import argparse, os, struct, sys
import numpy as np

# part, mesh in player.img, texture dictionary, texture name (CJ's starting clothes)
PARTS = [("head", "player_face", "face"), ("vest", "vest", "vest"), ("jeans", "jeansdenim", "legs"),
         ("sneaker", "sneakerbincblk", "sneakerbincblk"), ("hands", "player_torso", "torso")]
# place of each texture in the 512x512 atlas: x, y, w, h
CELLS = [(0, 256, 128, 128), (0, 0, 256, 256), (256, 256, 128, 256), (128, 256, 64, 64), (256, 0, 256, 256)]
ATLAS = 512
# the order gameplay/cj.c knows them in
CLIPS = ["IDLE_stance", "WALK_player", "run_player", "sprint_civi", "JUMP_launch", "JUMP_glide", "JUMP_land",
         "FALL_fall", "FightA_1", "FightA_2", "FightA_3", "FightA_M", "FightA_G", "WEAPON_crouch",
         "Crouch_Roll_L", "XPRESSscratch", "GunCrouchFwd"]
MOVING = {"WALK_player", "run_player", "sprint_civi", "GunCrouchFwd"}
# animations of the upper body only, and what the rest of him does under them
UNDER = {"FightA_M": "run_player"}
RATE = 30.0


def chunks(d, o, end):
    while o + 12 <= end:
        t, s, v = struct.unpack_from("<III", d, o)
        if t == 0 and s == 0:
            return
        if o + 12 + s > end:
            sys.exit("damaged RenderWare data")
        yield t, o + 12, s
        o += 12 + s


def child(d, o, s, kind):
    for t, a, b in chunks(d, o, o + s):
        if t == kind:
            return a, b
    sys.exit(f"RenderWare chunk {kind:#x} is missing")


def read_img(path):
    d = open(path, "rb").read()
    if d[:4] != b"VER2":
        sys.exit(f"{path}: not a GTA SA archive")
    out = {}
    for i in range(struct.unpack_from("<I", d, 4)[0]):
        off, stream, arch = struct.unpack_from("<IHH", d, 8 + i * 32)
        name = d[16 + i * 32:40 + i * 32].split(b"\0")[0].decode("latin1").lower()
        out[name] = d[off * 2048:(off + (stream or arch)) * 2048]
    return out


def read_part(d):
    """The first clump (CJ's normal body; the other two are the fat and muscle shapes)."""
    _, co, cs = next(chunks(d, 0, len(d)))
    fo, fs = child(d, co, cs, 0x0E)
    ids, hierarchy, parents = [], None, []
    for t, a, b in chunks(d, fo, fo + fs):
        if t == 1:
            for i in range(struct.unpack_from("<I", d, a)[0]):
                parents.append(struct.unpack_from("<i", d, a + 4 + i * 56 + 48)[0])
                m = struct.unpack_from("<12f", d, a + 4 + i * 56)
                ids.append([None, m])
    n = 0
    for t, a, b in chunks(d, fo, fo + fs):
        if t == 3:
            h = next(((x, y) for k, x, y in chunks(d, a, a + b) if k == 0x11E), None)
            if h is None:
                n += 1
                continue
            _, node, count = struct.unpack_from("<IiI", d, h[0])
            ids[n][0] = node
            if count:
                hierarchy = [struct.unpack_from("<iii", d, h[0] + 20 + k * 12) for k in range(count)]
            n += 1
    lo, ls = child(d, co, cs, 0x1A)
    go, gs = child(d, lo, ls, 0x0F)
    so, ss = child(d, go, gs, 1)
    flags, ntri, nvert, _ = struct.unpack_from("<IIII", d, so)
    if flags & 0x01000000:
        sys.exit("this mesh is in the PS2's packed form, which is not handled")
    o = so + 16
    if flags & 0x08:
        o += nvert * 4
    nuv = (flags >> 16) & 0xFF or (2 if flags & 0x80 else 1 if flags & 0x04 else 0)
    uv = np.frombuffer(d, "<f4", nvert * 2, o).reshape(nvert, 2)
    o += nvert * 8 * nuv
    tri = np.frombuffer(d, "<u2", ntri * 4, o).reshape(ntri, 4)[:, [1, 0, 3]]
    o += ntri * 8 + 24
    pos = np.frombuffer(d, "<f4", nvert * 3, o).reshape(nvert, 3)
    eo, es = child(d, go, gs, 3)
    ko, ks = child(d, eo, es, 0x116)
    nbones, used = d[ko], d[ko + 1]
    p = ko + 4 + used
    bone = np.frombuffer(d, "u1", nvert * 4, p).reshape(nvert, 4)
    p += nvert * 4
    weight = np.frombuffer(d, "<f4", nvert * 4, p).reshape(nvert, 4)
    p += nvert * 16
    inv = np.frombuffer(d, "<f4", nbones * 16, p).reshape(nbones, 4, 4).astype(np.float64).copy()
    inv[:, :3, 3] = 0
    inv[:, 3, 3] = 1
    return dict(uv=uv, tri=tri, pos=pos, bone=bone, weight=weight, inv=inv, hierarchy=hierarchy,
                frame_ids=[i[0] for i in ids], frame_mtx=[i[1] for i in ids], parents=parents)


def skeleton(part):
    """Bones in skin order: HAnim id, parent index, bind position in the parent."""
    ids = [h[0] for h in part["hierarchy"]]
    frame_of = {bid: f for f, bid in enumerate(part["frame_ids"]) if bid is not None}
    index_of_frame = {frame_of[b]: i for i, b in enumerate(ids) if b in frame_of}
    parent, offset = [], []
    for bid in ids:
        f = frame_of[bid]
        parent.append(index_of_frame.get(part["parents"][f], -1))
        offset.append(part["frame_mtx"][f][9:12])
    return ids, parent, np.array(offset), [np.array(part["frame_mtx"][frame_of[b]][:9]).reshape(3, 3) for b in ids]


def unswizzle(src, w, h):
    y, x = np.mgrid[0:h, 0:w]
    block = (y & ~0xF) * w + (x & ~0xF) * 2
    swap = (((y + 8) >> 4) & 1) * 4
    ypos = (((y & ~3) >> 1) + (y & 1)) & 7
    at = block + ypos * w * 2 + ((x + swap) & 7) * 4 + ((y >> 1) & 1) + ((x >> 2) & 2)
    return src[at]


def read_txd(d, want):
    """One 8-bit texture of a PS2 texture dictionary, as h x w x 4 RGBA."""
    _, co, cs = next(chunks(d, 0, len(d)))
    for t, a, b in chunks(d, co, co + cs):
        if t != 0x15:
            continue
        names = [d[p:p + q].split(b"\0")[0].decode("latin1") for k, p, q in chunks(d, a, a + b) if k == 2]
        if names[0].lower() != want.lower():
            continue
        _, body = 0, [(p, q) for k, p, q in chunks(d, a, a + b) if k == 1]
        o, s = body[-1]
        parts = list(chunks(d, o, o + s))
        head, data = parts[0], parts[1]
        w, h = struct.unpack_from("<II", d, head[1])
        fmt = struct.unpack_from("<I", d, head[1] + 12)[0]
        data_size, pal_size = struct.unpack_from("<II", d, head[1] + 48)
        if not fmt & 0x2000:
            sys.exit(f"{want}: not an 8-bit texture")
        raw = np.frombuffer(d, "u1", w * h, data[1] + 80)
        pal = np.frombuffer(d, "u1", 1024, data[1] + data_size + 80).reshape(256, 4).copy()
        order = np.arange(256)
        order = np.where((order & 0x18) == 8, order + 8, np.where((order & 0x18) == 16, order - 8, order))
        pal = pal[order]
        pal[:, 3] = np.minimum(pal[:, 3].astype(int) * 2, 255)
        pictures = [pal[unswizzle(raw, w, h)], pal[raw.reshape(h, w)]]
        # the right reading is the smooth one
        rough = [np.abs(np.diff(p[:, :, :3].astype(int), axis=1)).mean() for p in pictures]
        return pictures[int(np.argmin(rough))]
    sys.exit(f"texture {want} is missing")


def read_ifp(path):
    d = open(path, "rb").read()
    if d[:4] != b"ANP3":
        sys.exit(f"{path}: not a San Andreas animation file")
    o, out = 36, {}
    for _ in range(struct.unpack_from("<I", d, 32)[0]):
        name = d[o:o + 24].split(b"\0")[0].decode()
        nobj = struct.unpack_from("<I", d, o + 24)[0]
        o += 36
        tracks = {}
        for _ in range(nobj):
            kind, nframe, bid = struct.unpack_from("<IIi", d, o + 24)
            o += 36
            if kind not in (3, 4):
                sys.exit(f"{name}: unknown key frame type {kind}")
            size = 16 if kind == 4 else 10
            keys = np.frombuffer(d, "<i2", nframe * size // 2, o).reshape(nframe, size // 2).astype(np.float64)
            o += nframe * size
            tracks[bid] = (keys[:, 4] / 60.0, keys[:, :4] / 4096.0 * [-1, -1, -1, 1], keys[:, 5:8] / 1024.0 if kind == 4 else None)
        out[name.lower()] = tracks
    return out


def qmat(q):
    """RenderWare's row-vector rotation of an IFP key."""
    x, y, z, w = q / np.linalg.norm(q)
    return np.array([[1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                     [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                     [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)]])


def matq(m):
    """The quaternion whose qmat() is m."""
    k = np.array([[m[0, 0] - m[1, 1] - m[2, 2], m[1, 0] + m[0, 1], m[2, 0] + m[0, 2], m[2, 1] - m[1, 2]],
                  [m[1, 0] + m[0, 1], m[1, 1] - m[0, 0] - m[2, 2], m[2, 1] + m[1, 2], m[0, 2] - m[2, 0]],
                  [m[2, 0] + m[0, 2], m[2, 1] + m[1, 2], m[2, 2] - m[0, 0] - m[1, 1], m[1, 0] - m[0, 1]],
                  [m[2, 1] - m[1, 2], m[0, 2] - m[2, 0], m[1, 0] - m[0, 1], m[0, 0] + m[1, 1] + m[2, 2]]]) / 3
    val, vec = np.linalg.eigh(k)
    q = vec[:, np.argmax(val)]
    return q if qmat(q).ravel() @ m.ravel() >= qmat(q * [-1, -1, -1, 1]).ravel() @ m.ravel() else q * [-1, -1, -1, 1]


def sample(times, values, t):
    i = int(np.searchsorted(times, t, "right"))
    if i == 0:
        return values[0]
    if i >= len(times):
        return values[-1]
    f = (t - times[i - 1]) / max(times[i] - times[i - 1], 1e-6)
    a, b = values[i - 1], values[i]
    if len(a) == 4 and a @ b < 0:
        b = -b
    return a + (b - a) * f


def build_clip(tracks, under, ids, bind_q, offset, moving):
    length = max(t[0][-1] for t in tracks.values())
    tracks = {**under, **tracks}
    n = max(2, int(round(length * RATE)) + 1)
    quats = np.zeros((n, len(ids), 4))
    trans = np.zeros((n, 2, 3))
    speed = 0.0
    for b, bid in enumerate(ids):
        tr = tracks.get(bid)
        for f in range(n):
            t = length * f / (n - 1)
            q = sample(tr[0], tr[1], t) if tr else bind_q[b]
            quats[f, b] = q / np.linalg.norm(q)
            if b < 2:
                trans[f, b] = sample(tr[0], tr[2], t) if tr and tr[2] is not None else offset[b]
    if 0 in ids and ids[0] == 0:
        move = trans[-1, 0] - trans[0, 0]
        if moving:
            speed = float(np.linalg.norm(move[:2]) / length)
        trans[:, 0, 0] = 0  # the game moves him, so the root stays over the feet
        trans[:, 0, 1] = 0
    return length, speed, quats, trans


def pose(quats, trans, parent, offset):
    world = [None] * len(parent)
    for b, p in enumerate(parent):
        m = np.eye(4)
        m[:3, :3] = qmat(quats[b])
        m[3, :3] = trans[b] if b < 2 else offset[b]
        world[b] = m if p < 0 else m @ world[p]
    return world


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("folder")
    ap.add_argument("-o", "--out", default="cj.bin")
    a = ap.parse_args()
    img = read_img(os.path.join(a.folder, "player.img"))
    anims = read_ifp(os.path.join(a.folder, "ped.ifp"))
    atlas = np.zeros((ATLAS, ATLAS, 4), np.uint8)
    base = None
    verts, uvs, tris = [], [], []
    for (mesh, txd, tex), (cx, cy, cw, ch) in zip(PARTS, CELLS):
        part = read_part(img[mesh + ".dff"])
        pic = read_txd(img[txd + ".txd"], tex)
        yi, xi = np.arange(ch) * pic.shape[0] // ch, np.arange(cw) * pic.shape[1] // cw
        atlas[cy:cy + ch, cx:cx + cw] = pic[yi][:, xi]
        atlas[cy:cy + ch, cx:cx + cw, 3] = 255
        if base is None:
            base = part
        first = len(verts)
        for v in range(len(part["pos"])):
            inf = sorted(((float(w), int(b)) for w, b in zip(part["weight"][v], part["bone"][v]) if w > 0.001),
                         reverse=True)[:3]
            total = sum(w for w, _ in inf)
            p = np.append(part["pos"][v], 1.0)
            rec = [(b, w / total, (p @ part["inv"][b])[:3]) for w, b in inf]
            verts.append(rec + [(0, 0.0, np.zeros(3))] * (3 - len(rec)))
            u, t = np.clip(part["uv"][v], 0.002, 0.998)
            uvs.append(((cx + u * cw) / ATLAS, (cy + t * ch) / ATLAS))
        tris += [tuple(first + int(i) for i in t) for t in part["tri"]]

    ids, parent, offset, bind_m = skeleton(base)
    if any(p >= i for i, p in enumerate(parent)):
        sys.exit("unexpected bone order")
    bind_q = [matq(m) for m in bind_m]
    clips = []
    for name in CLIPS:
        if name.lower() not in anims:
            sys.exit(f"ped.ifp has no animation {name}")
        under = anims[UNDER.get(name, "IDLE_stance").lower()]
        if name not in UNDER:  # fingers and face only: the legs and root are the animation's own
            under = {k: v for k, v in under.items() if k not in (0, 1, 2)}
        clips.append(build_clip(anims[name.lower()], under, ids, bind_q, offset, name in MOVING))

    # Stand the idle pose up: which way is up and forward, the soles and the height.
    world = pose(clips[0][2][0], clips[0][3][0], parent, offset)
    pts = np.array([sum(w * (np.append(p, 1) @ world[b])[:3] for b, w, p in v if w) for v in verts])
    bone_at = lambda bid: world[ids.index(bid)][3, :3]
    up = bone_at(5) - (bone_at(43) + bone_at(53)) / 2  # head above the feet
    up = np.eye(3)[np.argmax(np.abs(up))] * np.sign(up[np.argmax(np.abs(up))])
    toes = (bone_at(44) - bone_at(43)) + (bone_at(54) - bone_at(53))
    toes -= up * (toes @ up)
    fwd = np.eye(3)[np.argmax(np.abs(toes))] * np.sign(toes[np.argmax(np.abs(toes))])
    side = np.cross(up, fwd)
    frame = np.column_stack([side, up, fwd])  # model -> x side, y up, z forward
    pts = pts @ frame
    low, height = pts[:, 1].min(), np.ptp(pts[:, 1])
    lo, hi = pts.min(0), pts.max(0)
    print(f"idle pose: size {np.round(hi - lo, 2)} (x side, y up, z front); soles at {low:.2f}")
    if not 1.4 < height < 2.3 or hi[1] - lo[1] < 2 * max(hi[0] - lo[0], hi[2] - lo[2]):
        sys.exit("the idle pose did not stand up: the animation reading is wrong")

    with open(a.out, "wb") as f:
        f.write(b"CJM1" + struct.pack("<5I", len(ids), len(verts), len(tris) * 3, len(clips), ATLAS))
        f.write(struct.pack("<2f", low, height))
        f.write(frame.astype("<f4").tobytes())
        f.write(atlas[:, :, ::-1].tobytes())  # the port's texture order: a, b, g, r
        for b in range(len(ids)):
            f.write(struct.pack("<i3f", parent[b], *offset[b]))
        for v, uv in zip(verts, uvs):
            f.write(struct.pack("<2f", *uv))
            for b, w, p in v:
                f.write(struct.pack("<I4f", b, w, *p))
        f.write(np.array(tris, "<u2").tobytes())
        if len(tris) * 3 % 2:
            f.write(b"\0\0")
        for length, speed, quats, trans in clips:
            f.write(struct.pack("<I2f", len(quats), length, speed))
            f.write(quats.astype("<f4").tobytes())
            f.write(trans.astype("<f4").tobytes())
    print(f"{a.out}: {len(tris)} triangles, {len(verts)} vertices, {len(ids)} bones, {len(clips)} animations")
    for name, (length, speed, *_rest) in zip(CLIPS, clips):
        print(f"  {name:14} {length:5.2f} s" + (f"  {speed:.2f} m/s" if speed else ""))


if __name__ == "__main__":
    main()
