#include "gameplay/castle_data.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ROM offsets of MIO0 blocks, then offsets inside them. */
#define HALL_LEVEL 0x396340u /* segment 7: the castle's models and collision */
#define HALL_TEXTURES 0x365980u /* segment 9 */
#define HALL_COLLISION 0x68B88u
#define HALL_ROOMS 0x7782Cu
#define HALL_ROOM 1
#define GROUNDS_LEVEL 0x44ABC0u /* segment 7 */
#define GROUNDS_TEXTURES 0x35ED10u /* segment 9 */
#define GROUNDS_COLLISION 0xF3A0u
#define GROUNDS_WATER 0x115A4u
#define GROUNDS_WATERFALL 0x11752u
#define TREE_ACTOR 0x201410u  /* segment 3 */
#define COMMON 0x108A40u      /* segment 2: the water texture */
#define WATER_TEXTURE 0x02014AB8u

typedef struct {
    uint8_t *p;
    size_t n;
} Seg;

typedef struct {
    Seg seg2, seg3, seg7, seg9;
    int fmt;
    NwCdTri *sink; /* where triangles go when not to out->tris */
    int nsink, maxsink;
    NwCdHall *out;
    NwCdVert vb[16];
    uint8_t alpha[16];
    uint32_t image, loaded;
    int w, h, cm_s, cm_t, uls, ult;
    float scale_s, scale_t;
    bool lighting, textured, cutout, decal, bad;
    float lcol[3], ldir[3], amb[3];
} Dec;

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static int be16s(const uint8_t *p)
{
    int v = p[0] << 8 | p[1];
    return v >= 0x8000 ? v - 0x10000 : v;
}

static Seg mio0(const uint8_t *rom, size_t size, size_t at)
{
    Seg s = { NULL, 0 };
    if (at + 16 > size || memcmp(rom + at, "MIO0", 4) != 0) {
        return s;
    }
    size_t n = be32(rom + at + 4), c = at + be32(rom + at + 8), u = at + be32(rom + at + 12), bit = at + 16;
    uint8_t *o = n && n < 0x200000 ? malloc(n) : NULL;
    size_t len = 0;
    unsigned mask = 0, left = 0;
    while (o && len < n) {
        if (!left) {
            if (bit >= size) break;
            mask = rom[bit++];
            left = 8;
        }
        if (mask & 0x80) {
            if (u >= size) break;
            o[len++] = rom[u++];
        } else {
            if (c + 2 > size) break;
            unsigned v = (unsigned)rom[c] << 8 | rom[c + 1];
            c += 2;
            size_t count = (v >> 12) + 3, back = (v & 0xFFF) + 1;
            if (back > len) break;
            for (; count && len < n; count--, len++) o[len] = o[len - back];
        }
        mask <<= 1;
        left--;
    }
    if (len != n) {
        free(o);
        return s;
    }
    s.p = o;
    s.n = n;
    return s;
}

static const uint8_t *at(Dec *d, uint32_t address, size_t need)
{
    uint32_t seg = address >> 24;
    Seg *s = seg == 2 ? &d->seg2 : seg == 3 ? &d->seg3 : seg == 7 ? &d->seg7 : seg == 9 ? &d->seg9 : NULL;
    size_t off = address & 0xFFFFFF;
    if (!s || off + need > s->n) {
        return NULL;
    }
    return s->p + off;
}

static int texture(Dec *d)
{
    NwCdHall *o = d->out;
    int w = d->w, h = d->h;
    if (!d->loaded) {
        w = h = 4; /* shaded only: a white square */
    }
    for (int i = 0; i < o->ntextures; i++) {
        NwCdTexture *t = &o->textures[i];
        if (t->address == d->loaded && t->w == w && t->h == h && t->cutout == d->cutout && t->decal == d->decal) {
            return i;
        }
    }
    const uint8_t *p = d->loaded && w > 0 && h > 0 && w <= 64 && h <= 64 ? at(d, d->loaded, (size_t)(w * h) * 2) : NULL;
    if ((d->loaded && !p) || o->ntextures >= NW_CD_TEXTURES) {
        return -1;
    }
    NwCdTexture *t = &o->textures[o->ntextures];
    *t = (NwCdTexture){ d->loaded, w, h, (d->cm_s & 2) != 0, (d->cm_t & 2) != 0, d->cutout, d->decal, false, NULL };
    t->abgr = malloc((size_t)(w * h) * 4);
    if (!t->abgr) {
        return -1;
    }
    for (int i = 0; i < w * h; i++) {
        if (!p) {
            memset(t->abgr + i * 4, 255, 4);
            continue;
        }
        if (d->fmt == 3) { /* IA16 */
            t->abgr[i * 4 + 0] = p[i * 2 + 1];
            t->abgr[i * 4 + 1] = t->abgr[i * 4 + 2] = t->abgr[i * 4 + 3] = p[i * 2];
            continue;
        }
        unsigned v = (unsigned)p[i * 2] << 8 | p[i * 2 + 1];
        t->abgr[i * 4 + 0] = v & 1 ? 255 : 0;
        t->abgr[i * 4 + 1] = (uint8_t)(((v >> 1) & 31) * 255 / 31);
        t->abgr[i * 4 + 2] = (uint8_t)(((v >> 6) & 31) * 255 / 31);
        t->abgr[i * 4 + 3] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
    }
    return o->ntextures++;
}

static void vertices(Dec *d, uint32_t w0, uint32_t w1)
{
    int n = (int)((w0 >> 20) & 15) + 1, v0 = (int)((w0 >> 16) & 15);
    const uint8_t *p = at(d, w1, (size_t)n * 16);
    if (!p || v0 + n > 16) {
        d->bad = true;
        return;
    }
    for (int i = 0; i < n; i++, p += 16) {
        NwCdVert *v = &d->vb[v0 + i];
        for (int k = 0; k < 3; k++) v->pos[k] = (float)be16s(p + k * 2);
        v->uv[0] = (float)be16s(p + 8) * d->scale_s / 32.0f - (float)d->uls / 4.0f;
        v->uv[1] = (float)be16s(p + 10) * d->scale_t / 32.0f - (float)d->ult / 4.0f;
        if (d->lighting) { /* the colour bytes are a normal */
            float nx = (float)(int8_t)p[12] / 127.0f, ny = (float)(int8_t)p[13] / 127.0f,
                  nz = (float)(int8_t)p[14] / 127.0f;
            float len = sqrtf(d->ldir[0] * d->ldir[0] + d->ldir[1] * d->ldir[1] + d->ldir[2] * d->ldir[2]);
            float k = len > 0.0f ? (nx * d->ldir[0] + ny * d->ldir[1] + nz * d->ldir[2]) / len : 0.0f;
            k = k > 0.0f ? k : 0.0f;
            for (int c = 0; c < 3; c++) v->col[c] = fminf(255.0f, d->amb[c] + d->lcol[c] * k);
        } else {
            for (int c = 0; c < 3; c++) v->col[c] = (float)p[12 + c];
        }
    }
}

static void light(Dec *d, uint32_t w0, uint32_t w1)
{
    const uint8_t *p = at(d, w1, 11);
    int which = (int)((w0 >> 16) & 255);
    if (!p) {
        return; /* a light outside these segments: keep the last */
    }
    if (which == 0x86) {
        for (int k = 0; k < 3; k++) d->lcol[k] = (float)p[k], d->ldir[k] = (float)(int8_t)p[8 + k];
    } else if (which == 0x88) {
        for (int k = 0; k < 3; k++) d->amb[k] = (float)p[k];
    }
}

/* Fast3D, only as far as the castle's display lists go. */
static void display_list(Dec *d, uint32_t address, int depth)
{
    for (int steps = 0; steps < 4000 && !d->bad; steps++, address += 8) {
        const uint8_t *p = at(d, address, 8);
        if (!p) {
            /* A list kept outside the two segments (the game's shared ones): nothing to draw. */
            return;
        }
        uint32_t w0 = be32(p), w1 = be32(p + 4);
        switch (w0 >> 24) {
        case 0x04: vertices(d, w0, w1); break;
        case 0xBF: {
            int i = (int)((w1 >> 16) & 255) / 10, j = (int)((w1 >> 8) & 255) / 10, k = (int)(w1 & 255) / 10;
            int t = d->textured ? texture(d) : -1;
            int *count = d->sink ? &d->nsink : &d->out->ntris;
            if (t >= 0 && *count < (d->sink ? d->maxsink : NW_CD_TRIS) && i < 16 && j < 16 && k < 16) {
                NwCdTri *tri = &(d->sink ? d->sink : d->out->tris)[(*count)++];
                tri->texture = t;
                tri->v[0] = d->vb[i];
                tri->v[1] = d->vb[j];
                tri->v[2] = d->vb[k];
                for (int c = 0; c < 3; c++) {
                    tri->v[c].uv[0] /= (float)d->out->textures[t].w;
                    tri->v[c].uv[1] /= (float)d->out->textures[t].h;
                }
            }
            break;
        }
        case 0x06:
            if (depth < 8) display_list(d, w1, depth + 1);
            if ((w0 >> 16) & 255) return; /* a branch */
            break;
        case 0xB8: return;
        case 0xFD: d->image = w1; break;
        case 0xF3: d->loaded = d->image; break;
        case 0xF2:
            if (((w1 >> 24) & 7) == 0) {
                d->uls = (int)((w0 >> 12) & 0xFFF);
                d->ult = (int)(w0 & 0xFFF);
                d->w = (((int)((w1 >> 12) & 0xFFF) - d->uls) >> 2) + 1;
                d->h = (((int)(w1 & 0xFFF) - d->ult) >> 2) + 1;
            }
            break;
        case 0xF5:
            if (((w1 >> 24) & 7) == 0) {
                d->cm_t = (int)((w1 >> 18) & 3);
                d->cm_s = (int)((w1 >> 8) & 3);
                d->fmt = (int)((w0 >> 21) & 7);
            }
            break;
        case 0xBB:
            d->textured = (w0 & 0xFF) != 0;
            d->scale_s = (float)(w1 >> 16) / 65536.0f;
            d->scale_t = (float)(w1 & 0xFFFF) / 65536.0f;
            break;
        case 0xB6: if (w1 & 0x20000) d->lighting = false; break;
        case 0xB7: if (w1 & 0x20000) d->lighting = true; break;
        case 0x03: light(d, w0, w1); break;
        default: break;
        }
    }
}

static void add_solid(NwCdHall *o, const float a[3], const float b[3], const float c[3])
{
    if (o->nsolid < NW_CD_FLOORS) {
        memcpy(o->solid[o->nsolid][0], a, sizeof(float) * 3);
        memcpy(o->solid[o->nsolid][1], b, sizeof(float) * 3);
        memcpy(o->solid[o->nsolid][2], c, sizeof(float) * 3);
        o->nsolid++;
    }
}

/* rooms: NULL to take every triangle. Leaves *after just past the triangle list. */
static bool collision(Dec *d, size_t start, const uint8_t *rooms, const uint8_t **after)
{
    const uint8_t *end = d->seg7.p + d->seg7.n, *p = d->seg7.p + start;
    if (start + 4 > d->seg7.n || be16s(p) != 0x40) {
        return false;
    }
    int nv = be16s(p + 2);
    const uint8_t *verts = p + 4;
    p = verts + nv * 6;
    int tri = 0;
    while (p + 4 <= end) {
        int type = be16s(p);
        if (type == 0x41) {
            *after = p + 2;
            return d->out->nsolid > 0;
        }
        int count = be16s(p + 2);
        /* These surface types carry a force after each triangle. */
        bool force = type == 0x04 || type == 0x0E || type == 0x24 || type == 0x25 || type == 0x27 || type == 0x2C ||
                     type == 0x2D;
        p += 4;
        for (int i = 0; i < count && p + 8 <= end; i++, tri++) {
            bool wanted = !rooms || (rooms + tri < end && rooms[tri] == HALL_ROOM);
            if (wanted && type != 0x72) { /* 0x72 stops SM64's camera only */
                float v[3][3];
                for (int k = 0; k < 3; k++) {
                    int index = be16s(p + k * 2);
                    if (index < 0 || index >= nv) return false;
                    for (int c = 0; c < 3; c++) v[k][c] = (float)be16s(verts + index * 6 + c * 2);
                }
                add_solid(d->out, v[0], v[1], v[2]);
            }
            p += force ? 8 : 6;
        }
    }
    return false;
}

/* The trees are among the collision's "special objects"; each gets a square post to bump into. */
static void trees(Dec *d, const uint8_t *p)
{
    const uint8_t *end = d->seg7.p + d->seg7.n;
    NwCdHall *o = d->out;
    if (p + 4 > end || be16s(p) != 0x43) {
        return;
    }
    int count = be16s(p + 2);
    p += 4;
    for (int i = 0; i < count && p + 10 <= end; i++) {
        int preset = be16s(p);
        if (preset == 0x65) { /* the one object ahead of them, with a turn */
            p += 10;
            continue;
        }
        if (preset != 0x79 || o->ntrees >= NW_CD_TREES) {
            break;
        }
        float *t = o->trees[o->ntrees++];
        for (int c = 0; c < 3; c++) t[c] = (float)be16s(p + 2 + c * 2);
        p += 8;
        static const float corner[4][2] = { { 1, 1 }, { 1, -1 }, { -1, -1 }, { -1, 1 } };
        for (int k = 0; k < 4; k++) {
            const float *a = corner[k], *b = corner[(k + 1) & 3];
            float a0[3] = { t[0] + a[0] * 45.0f, t[1], t[2] + a[1] * 45.0f };
            float b0[3] = { t[0] + b[0] * 45.0f, t[1], t[2] + b[1] * 45.0f };
            float a1[3] = { a0[0], t[1] + 500.0f, a0[2] }, b1[3] = { b0[0], t[1] + 500.0f, b0[2] };
            add_solid(o, a0, b0, b1);
            add_solid(o, a0, b1, a1);
        }
    }
}

static void water_tri(NwCdHall *o, int texture, NwCdVert a, NwCdVert b, NwCdVert c)
{
    if (o->ntris < NW_CD_TRIS) {
        o->tris[o->ntris++] = (NwCdTri){ texture, { a, b, c } };
    }
}

/* The moat, the lake and the waterfall, which SM64 builds in code rather than display lists. */
static bool water(Dec *d)
{
    NwCdHall *o = d->out;
    d->cutout = d->decal = false;
    d->loaded = WATER_TEXTURE;
    d->w = d->h = 32;
    d->cm_s = d->cm_t = d->fmt = 0;
    int tex = texture(d);
    if (tex < 0 || GROUNDS_WATERFALL + 16 * 10 > d->seg7.n) {
        return false;
    }
    o->textures[tex].water = true;
    const uint8_t *p = d->seg7.p + GROUNDS_WATER;
    int count = be16s(p);
    for (int i = 0; i < count && i < NW_CD_WATERS; i++) {
        float *w = o->waters[o->nwaters++];
        for (int k = 0; k < 5; k++) w[k] = (float)be16s(p + 2 + i * 12 + 2 + k * 2);
        const int n = 4; /* a grid, so no triangle is huge */
        for (int x = 0; x < n; x++) {
            for (int z = 0; z < n; z++) {
                NwCdVert v[4];
                for (int k = 0; k < 4; k++) {
                    float px = w[0] + (w[2] - w[0]) * (float)(x + (k == 1 || k == 2)) / (float)n;
                    float pz = w[1] + (w[3] - w[1]) * (float)(z + (k >= 2)) / (float)n;
                    v[k] = (NwCdVert){ { px, w[4], pz }, { px / 1024.0f, pz / 1024.0f }, { 255, 255, 255 } };
                }
                water_tri(o, tex, v[0], v[1], v[2]);
                water_tri(o, tex, v[0], v[2], v[3]);
            }
        }
    }
    NwCdVert f[16]; /* four columns of four: x, y, z, u, v */
    for (int i = 0; i < 16; i++) {
        const uint8_t *q = d->seg7.p + GROUNDS_WATERFALL + i * 10;
        f[i] = (NwCdVert){ { (float)be16s(q), (float)be16s(q + 2), (float)be16s(q + 4) },
                           { (float)be16s(q + 6) / 2.0f, (float)be16s(q + 8) / 3.0f },
                           { 255, 255, 255 } };
    }
    for (int col = 0; col < 3; col++) {
        for (int row = 0; row < 3; row++) {
            int a = col * 4 + row;
            water_tri(o, tex, f[a], f[a + 1], f[a + 5]);
            water_tri(o, tex, f[a], f[a + 5], f[a + 4]);
        }
    }
    return true;
}

typedef struct {
    uint32_t address;
    bool cutout, decal;
} List;

static bool lists(Dec *d, const List *l, size_t n)
{
    for (size_t i = 0; i < n && !d->bad; i++) {
        d->cutout = l[i].cutout;
        d->decal = l[i].decal;
        d->lighting = d->textured = true;
        display_list(d, l[i].address, 0);
    }
    return !d->bad;
}

bool nw_castle_decode(const uint8_t *rom, size_t size, NwCdArea area, NwCdHall *out)
{
    /* Each area's display lists, as its geo layout draws them. */
    static const List hall[] = { { 0x07028FD0u, false, false }, { 0x07029578u, true, false },
                                 { 0x0702A650u, false, false }, { 0x0702AA10u, false, true },
                                 { 0x0702AB20u, true, false } };
    static const List grounds[] = { { 0x07006D70u, false, false }, { 0x070095F0u, false, false },
                                    { 0x0700A860u, true, false },  { 0x0700B1D0u, false, true },
                                    { 0x0700BA20u, true, false },  { 0x0700C430u, false, true },
                                    { 0x0700C210u, false, false } };
    static const List tree[] = { { 0x0302FEE8u, true, false } };
    bool outside = area == NW_CD_GROUNDS;
    memset(out, 0, sizeof(*out));
    Dec d = { .out = out, .seg7 = mio0(rom, size, outside ? GROUNDS_LEVEL : HALL_LEVEL),
              .seg9 = mio0(rom, size, outside ? GROUNDS_TEXTURES : HALL_TEXTURES) };
    bool ok = d.seg7.p && d.seg9.p;
    d.lighting = d.textured = true;
    d.scale_s = d.scale_t = 1.0f;
    ok = ok && (outside ? lists(&d, grounds, sizeof(grounds) / sizeof(grounds[0]))
                        : lists(&d, hall, sizeof(hall) / sizeof(hall[0])));
    ok = ok && out->ntris > 0;
    const uint8_t *after = NULL;
    if (ok && !outside) {
        ok = d.seg7.n > HALL_ROOMS && collision(&d, HALL_COLLISION, d.seg7.p + HALL_ROOMS, &after);
    } else if (ok) {
        d.seg2 = mio0(rom, size, COMMON);
        d.seg3 = mio0(rom, size, TREE_ACTOR);
        ok = d.seg2.p && d.seg3.p && d.seg7.n > GROUNDS_WATER + 2 + NW_CD_WATERS * 12 &&
             collision(&d, GROUNDS_COLLISION, NULL, &after);
        if (ok) {
            trees(&d, after);
            d.sink = out->tree;
            d.maxsink = 2;
            d.loaded = 0;
            d.cm_s = d.cm_t = 2;
            ok = lists(&d, tree, 1) && d.nsink == 2;
            d.sink = NULL;
            ok = ok && water(&d);
        }
    }
    free(d.seg2.p);
    free(d.seg3.p);
    free(d.seg7.p);
    free(d.seg9.p);
    return ok;
}
