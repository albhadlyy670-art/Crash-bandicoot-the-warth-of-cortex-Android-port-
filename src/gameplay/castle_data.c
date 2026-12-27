#include "gameplay/castle_data.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define ROM_LEVEL 0x396340u    /* MIO0: segment 7, the castle's models and collision */
#define ROM_TEXTURES 0x365980u /* MIO0: segment 9, the inside textures */
#define COLLISION 0x68B88u     /* offsets in segment 7 */
#define ROOMS 0x7782Cu
#define HALL_ROOM 1

typedef struct {
    uint8_t *p;
    size_t n;
} Seg;

typedef struct {
    Seg seg7, seg9;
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
    Seg *s = address >> 24 == 7 ? &d->seg7 : address >> 24 == 9 ? &d->seg9 : NULL;
    size_t off = address & 0xFFFFFF;
    if (!s || off + need > s->n) {
        return NULL;
    }
    return s->p + off;
}

static int texture(Dec *d)
{
    NwCdHall *o = d->out;
    for (int i = 0; i < o->ntextures; i++) {
        NwCdTexture *t = &o->textures[i];
        if (t->address == d->loaded && t->w == d->w && t->h == d->h && t->cutout == d->cutout && t->decal == d->decal) {
            return i;
        }
    }
    const uint8_t *p = d->w > 0 && d->h > 0 && d->w <= 64 && d->h <= 64 ? at(d, d->loaded, (size_t)(d->w * d->h) * 2) : NULL;
    if (!p || o->ntextures >= NW_CD_TEXTURES) {
        return -1;
    }
    NwCdTexture *t = &o->textures[o->ntextures];
    *t = (NwCdTexture){ d->loaded, d->w, d->h, (d->cm_s & 2) != 0, (d->cm_t & 2) != 0, d->cutout, d->decal, NULL };
    t->abgr = malloc((size_t)(d->w * d->h) * 4);
    if (!t->abgr) {
        return -1;
    }
    for (int i = 0; i < d->w * d->h; i++) { /* RGBA16, 5551 */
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
            if (t >= 0 && d->out->ntris < NW_CD_TRIS && i < 16 && j < 16 && k < 16) {
                NwCdTri *tri = &d->out->tris[d->out->ntris++];
                tri->texture = t;
                tri->v[0] = d->vb[i];
                tri->v[1] = d->vb[j];
                tri->v[2] = d->vb[k];
                for (int c = 0; c < 3; c++) {
                    tri->v[c].uv[0] /= (float)d->w;
                    tri->v[c].uv[1] /= (float)d->h;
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

static bool collision(Dec *d)
{
    const uint8_t *p = d->seg7.p + COLLISION, *end = d->seg7.p + d->seg7.n;
    if (d->seg7.n < ROOMS || be16s(p) != 0x40) {
        return false;
    }
    int nv = be16s(p + 2);
    const uint8_t *verts = p + 4;
    p = verts + nv * 6;
    int tri = 0;
    while (p + 4 <= end) {
        int type = be16s(p);
        if (type == 0x41) {
            return d->out->nsolid > 0;
        }
        int count = be16s(p + 2);
        /* These surface types carry a force after each triangle. */
        bool force = type == 0x04 || type == 0x0E || type == 0x24 || type == 0x25 || type == 0x27 || type == 0x2C ||
                     type == 0x2D;
        p += 4;
        for (int i = 0; i < count && p + 8 <= end; i++, tri++) {
            const uint8_t *room = d->seg7.p + ROOMS + tri;
            if (room < end && *room == HALL_ROOM && d->out->nsolid < NW_CD_FLOORS) {
                for (int k = 0; k < 3; k++) {
                    int index = be16s(p + k * 2);
                    if (index < 0 || index >= nv) return false;
                    for (int c = 0; c < 3; c++) {
                        d->out->solid[d->out->nsolid][k][c] = (float)be16s(verts + index * 6 + c * 2);
                    }
                }
                d->out->nsolid++;
            }
            p += force ? 8 : 6;
        }
    }
    return false;
}

bool nw_castle_decode(const uint8_t *rom, size_t size, NwCdHall *out)
{
    /* The room's display lists, as its geo layout draws them. */
    static const struct {
        uint32_t address;
        bool cutout, decal;
    } lists[] = { { 0x07028FD0u, false, false }, { 0x07029578u, true, false }, { 0x0702A650u, false, false },
                  { 0x0702AA10u, false, true }, { 0x0702AB20u, true, false } };
    memset(out, 0, sizeof(*out));
    Dec d = { .out = out, .seg7 = mio0(rom, size, ROM_LEVEL), .seg9 = mio0(rom, size, ROM_TEXTURES) };
    bool ok = d.seg7.p && d.seg9.p;
    d.lighting = d.textured = true;
    d.scale_s = d.scale_t = 1.0f;
    for (size_t i = 0; ok && i < sizeof(lists) / sizeof(lists[0]); i++) {
        d.cutout = lists[i].cutout;
        d.decal = lists[i].decal;
        d.lighting = d.textured = true;
        display_list(&d, lists[i].address, 0);
        ok = !d.bad;
    }
    ok = ok && out->ntris > 0 && collision(&d);
    free(d.seg7.p);
    free(d.seg9.p);
    return ok;
}
