/* cj_gta.inc: GTA's weapon icons, crosshair and AK-47, read from the player's own GTA files, and the
   HUD round them. Included by cj.c, so the build needs no new entry. */

#define GTA_FILES "/storage/emulated/0/reSA/"

typedef struct { int w, h; uint8_t *abgr; } CjImage; /* texels a, b, g, r, as cj.bin's */

static struct {
    bool tried;
    CjImage fist, akicon, aktex, sight;
    int nverts, ntris;
    float *pos, *uv;
    uint16_t *index;
    struct numtl_s *mtl;
    int last_ammo;
} gta;

static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

/* a file inside gta3.img (version 2) */
static uint8_t *img_read(const char *name, size_t *size)
{
    SDL_IOStream *io = SDL_IOFromFile(GTA_FILES "models/gta3.img", "rb");
    uint8_t head[8], entry[32], *data = NULL;
    if (!io) return NULL;
    if (SDL_ReadIO(io, head, 8) == 8 && memcmp(head, "VER2", 4) == 0) {
        for (uint32_t i = 0, n = rd32(head + 4); i < n && SDL_ReadIO(io, entry, 32) == 32; i++) {
            entry[31] = 0;
            if (SDL_strcasecmp((char *)entry + 8, name) != 0) continue;
            size_t bytes = (size_t)(rd16(entry + 4) ? rd16(entry + 4) : rd16(entry + 6)) * 2048;
            data = SDL_malloc(bytes);
            if (data && (SDL_SeekIO(io, (Sint64)rd32(entry) * 2048, SDL_IO_SEEK_SET) < 0 || SDL_ReadIO(io, data, bytes) != bytes)) {
                SDL_free(data);
                data = NULL;
            }
            *size = bytes;
            break;
        }
    }
    SDL_CloseIO(io);
    return data;
}

/* the first child chunk of `type` in [p, end); its body and size */
static const uint8_t *chunk(const uint8_t *p, const uint8_t *end, uint32_t type, uint32_t *size)
{
    while (p && end - p >= 12) {
        uint32_t t = rd32(p), s = rd32(p + 4);
        if (s > (size_t)(end - p - 12)) break;
        if (t == type) {
            *size = s;
            return p + 12;
        }
        p += 12 + s;
    }
    return NULL;
}

static void dxt_block(const uint8_t *b, bool dxt3, uint8_t out[16][4])
{
    const uint8_t *c = dxt3 ? b + 8 : b;
    uint16_t c0 = rd16(c), c1 = rd16(c + 2);
    uint8_t pal[4][4];
    for (int i = 0; i < 2; i++) {
        uint16_t v = i ? c1 : c0;
        pal[i][0] = (uint8_t)(((v >> 11) & 31) * 255 / 31);
        pal[i][1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
        pal[i][2] = (uint8_t)((v & 31) * 255 / 31);
        pal[i][3] = 255;
    }
    for (int k = 0; k < 4; k++) {
        if (dxt3 || c0 > c1) {
            pal[2][k] = (uint8_t)((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = (uint8_t)((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = (uint8_t)((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
    }
    uint32_t bits = rd32(c + 4);
    for (int i = 0; i < 16; i++) {
        memcpy(out[i], pal[(bits >> (i * 2)) & 3], 4);
        if (dxt3) out[i][3] = (uint8_t)(((b[i / 2] >> ((i & 1) * 4)) & 15) * 17);
    }
}

/* the texture called `name` in a TXD */
static bool txd_find(const uint8_t *file, size_t size, const char *name, CjImage *out)
{
    uint32_t dsize, tsize, ssize;
    const uint8_t *dict = chunk(file, file + size, 0x16, &dsize);
    if (!dict) return false;
    for (const uint8_t *p = dict, *end = dict + dsize; (p = chunk(p, end, 0x15, &tsize)) != NULL; p += tsize) {
        const uint8_t *s = chunk(p, p + tsize, 0x01, &ssize);
        if (!s || ssize < 92 || SDL_strncasecmp((const char *)s + 8, name, 32) != 0) continue;
        uint32_t format = rd32(s + 72), d3d = rd32(s + 76);
        int w = rd16(s + 80), h = rd16(s + 82), depth = s[84], comp = s[87];
        const uint8_t *d = s + 88, *pal = NULL, *stop = s + ssize;
        if (format & 0x2000) pal = d, d += 1024;
        else if (format & 0x4000) pal = d, d += depth == 4 ? 64 : 128;
        if (w < 1 || h < 1 || w > 1024 || h > 1024 || stop - d < 4) return false;
        uint32_t bytes = rd32(d);
        d += 4;
        bool dxt1 = d3d == 0x31545844u || (rd32(s) == 8 && comp == 1);
        bool dxt3 = d3d == 0x33545844u || (rd32(s) == 8 && comp == 3);
        size_t need = dxt1 || dxt3 ? (size_t)((w + 3) / 4) * ((h + 3) / 4) * (dxt1 ? 8 : 16)
                                   : pal ? (size_t)w * h : (size_t)w * h * 4;
        if (bytes < need || (size_t)(stop - d) < need || (!dxt1 && !dxt3 && !pal && depth != 32)) return false;
        uint8_t *px = SDL_malloc((size_t)w * h * 4);
        if (!px) return false;
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) {
                uint8_t c[4];
                if (dxt1 || dxt3) {
                    uint8_t block[16][4];
                    int bs = dxt1 ? 8 : 16;
                    dxt_block(d + ((size_t)(y / 4) * ((w + 3) / 4) + x / 4) * bs, dxt3, block);
                    memcpy(c, block[(y & 3) * 4 + (x & 3)], 4);
                } else if (pal) { /* palette entries are r, g, b, a */
                    memcpy(c, pal + d[(size_t)y * w + x] * 4, 4);
                } else { /* b, g, r, a */
                    const uint8_t *t = d + ((size_t)y * w + x) * 4;
                    c[0] = t[2], c[1] = t[1], c[2] = t[0], c[3] = t[3];
                }
                uint8_t *q = px + ((size_t)y * w + x) * 4;
                q[0] = c[3], q[1] = c[2], q[2] = c[1], q[3] = c[0];
            }
        }
        out->w = w, out->h = h, out->abgr = px;
        return true;
    }
    return false;
}

/* the largest geometry of a DFF (the gun; the other is its muzzle flash) */
static void dff_load(const uint8_t *file, size_t size)
{
    uint32_t csize, lsize, gsize, ssize;
    const uint8_t *clump = chunk(file, file + size, 0x10, &csize);
    const uint8_t *list = clump ? chunk(clump, clump + csize, 0x1A, &lsize) : NULL;
    if (!list) return;
    for (const uint8_t *p = list, *end = list + lsize; (p = chunk(p, end, 0x0F, &gsize)) != NULL; p += gsize) {
        const uint8_t *s = chunk(p, p + gsize, 0x01, &ssize);
        if (!s || ssize < 16) continue;
        uint32_t flags = rd16(s), sets = s[2], ntris = rd32(s + 4), nverts = rd32(s + 8);
        if (!sets) sets = flags & 0x80 ? 2 : flags & 0x04 ? 1 : 0;
        if (!sets || !nverts || nverts > 4000 || ntris > 4000 || (int)ntris <= gta.ntris) continue;
        size_t at = 16 + (flags & 0x08 ? (size_t)nverts * 4 : 0);
        size_t uvs = at, tris = at + (size_t)sets * nverts * 8, verts = tris + (size_t)ntris * 8 + 24;
        if (verts + (size_t)nverts * 12 > ssize) continue;
        float *pos = SDL_malloc(nverts * 12), *uv = SDL_malloc(nverts * 8);
        uint16_t *index = SDL_malloc(ntris * 6);
        if (!pos || !uv || !index) return;
        memcpy(pos, s + verts, (size_t)nverts * 12);
        memcpy(uv, s + uvs, (size_t)nverts * 8);
        bool ok = true;
        for (uint32_t i = 0; i < ntris; i++) {
            const uint8_t *t = s + tris + i * 8;
            uint16_t v[3] = { rd16(t + 2), rd16(t), rd16(t + 6) };
            for (int k = 0; k < 3; k++) ok = ok && v[k] < nverts;
            memcpy(index + i * 3, v, 6);
        }
        if (!ok) continue;
        SDL_free(gta.pos), SDL_free(gta.uv), SDL_free(gta.index);
        gta.pos = pos, gta.uv = uv, gta.index = index;
        gta.nverts = (int)nverts, gta.ntris = (int)ntris;
    }
}

static void gta_load(void)
{
    if (gta.tried) return;
    gta.tried = true;
    size_t size = 0;
    uint8_t *f = SDL_LoadFile(GTA_FILES "models/hud.txd", &size);
    if (f) {
        txd_find(f, size, "fist", &gta.fist);
        txd_find(f, size, "siteM16", &gta.sight);
        SDL_free(f);
    }
    f = img_read("ak47.txd", &size);
    if (f) {
        txd_find(f, size, "ak47icon", &gta.akicon);
        txd_find(f, size, "ak47", &gta.aktex);
        SDL_free(f);
    }
    f = img_read("ak47.dff", &size);
    if (f) {
        dff_load(f, size);
        SDL_free(f);
    }
    nw_log_warn(NW_LOG_APP, "cj: fist %d, ak icon %d, ak texture %d, sight %d, ak triangles %d", gta.fist.w, gta.akicon.w,
                gta.aktex.w, gta.sight.w, gta.ntris);
}

/* --- 2D --------------------------------------------------------------------------------------- */

/* pixels from the top left; colours 0..255 */
static void box(float x, float y, float w, float h, int r, int g, int b)
{
    int colour = (int)((uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16 | 0x80u << 24);
    NuRndrRectUV2di((int)(x * 16.0f), (int)(y * 16.0f), (int)(w * 16.0f), (int)(h * 16.0f), 0.0f, 0.0f, 0.0f, 0.0f,
                    colour, NULL);
}

/* a picture as rectangles, n by n, mirrored if asked: runs of one colour are drawn as one */
static void picture(const CjImage *im, float x, float y, float side, int n, bool flip_x, bool flip_y, bool white)
{
    if (!im->abgr) return;
    float cell = side / (float)n;
    for (int row = 0; row < n; row++) {
        int from = 0;
        uint32_t run = 0;
        for (int col = 0; col <= n; col++) {
            uint32_t c = 0;
            if (col < n) {
                int sx = (flip_x ? n - 1 - col : col) * im->w / n, sy = (flip_y ? n - 1 - row : row) * im->h / n;
                const uint8_t *t = im->abgr + ((size_t)sy * im->w + sx) * 4;
                if (t[0] >= 128) {
                    int r = white ? 255 : t[3] & 0xF0, g = white ? 255 : t[2] & 0xF0, b = white ? 255 : t[1] & 0xF0;
                    c = 0x01000000u | (uint32_t)r | (uint32_t)g << 8 | (uint32_t)b << 16;
                }
            }
            if (c != run) {
                if (run) box(x + from * cell, y + row * cell, (col - from) * cell, cell, run & 255, (run >> 8) & 255, (run >> 16) & 255);
                run = c;
                from = col;
            }
        }
    }
}

/* seven-segment digits with a black edge; '$' and ':' too. Returns the width drawn. */
static float text(const char *s, float x, float y, float h, int r, int g, int b)
{
    static const uint8_t seg[10] = { 0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F };
    float w = h * 0.55f, t = h * 0.17f, start = x;
    for (; *s; s++) {
        for (int pass = 0; pass < 2; pass++) {
            float e = pass ? 0.0f : h * 0.08f;
            int cr = pass ? r : 0, cg = pass ? g : 0, cb = pass ? b : 0;
#define BAR(bx, by, bw, bh) box(x + (bx) - e, y + (by) - e, (bw) + 2 * e, (bh) + 2 * e, cr, cg, cb)
            if (*s == ':') {
                BAR(t * 0.5f, h * 0.25f, t, t);
                BAR(t * 0.5f, h * 0.65f, t, t);
            } else {
                int m = *s == '$' ? 0x6D : (*s >= '0' && *s <= '9') ? seg[*s - '0'] : 0;
                if (m & 0x01) BAR(0, 0, w, t);
                if (m & 0x02) BAR(w - t, 0, t, h / 2);
                if (m & 0x04) BAR(w - t, h / 2, t, h / 2);
                if (m & 0x08) BAR(0, h - t, w, t);
                if (m & 0x10) BAR(0, h / 2, t, h / 2);
                if (m & 0x20) BAR(0, 0, t, h / 2);
                if (m & 0x40) BAR(0, h / 2 - t / 2, w, t);
                if (*s == '$') BAR(w / 2 - t / 2, -t, t, h + 2 * t);
            }
#undef BAR
        }
        x += *s == ':' ? t * 2.6f : w + h * 0.14f;
    }
    return x - start;
}

static void gta_hud(const float v[8], bool aiming)
{
    float W = (float)nurndr_pixel_width, H = (float)nurndr_pixel_height, s = H / 448.0f;
    float left = W - 190.0f * s, top = 88.0f * s; /* below the touch buttons */
    bool ak = (int)v[4] == 30;
    char line[32];

    picture(ak ? &gta.akicon : &gta.fist, left, top, 70.0f * s, 32, false, false, false);
    if (ak) {
        SDL_snprintf(line, sizeof(line), "%d:%d", (int)SDL_max(v[6] - v[5], 0.0f), (int)v[5]);
        text(line, left + 4.0f * s, top + 72.0f * s, 11.0f * s, 255, 255, 255);
    }
    SDL_snprintf(line, sizeof(line), "%02d:%02d", (int)v[2], (int)v[3]);
    text(line, left + 80.0f * s, top + 4.0f * s, 22.0f * s, 225, 225, 225);

    box(left + 78.0f * s, top + 36.0f * s, 96.0f * s, 14.0f * s, 0, 0, 0);
    box(left + 80.0f * s, top + 38.0f * s, 92.0f * s, 10.0f * s, 90, 12, 16);
    box(left + 80.0f * s, top + 38.0f * s, 92.0f * s * SDL_clamp(v[0] / 100.0f, 0.0f, 1.0f), 10.0f * s, 180, 25, 29);

    SDL_snprintf(line, sizeof(line), "$%08d", (int)v[1]);
    text(line, left + 66.0f * s, top + 60.0f * s, 20.0f * s, 54, 104, 44);

    if (aiming && ak) { /* where GTA puts the third-person sight */
        float cx = W * 0.53f, cy = H * 0.4f, r = 24.0f * s;
        if (gta.sight.abgr) {
            for (int k = 0; k < 4; k++) {
                picture(&gta.sight, cx - (k & 1 ? 0.0f : r), cy - (k & 2 ? 0.0f : r), r, 16, k & 1, k & 2, true);
            }
        } else {
            box(cx - r, cy - s, r * 0.6f, 2 * s, 255, 255, 255);
            box(cx + r * 0.4f, cy - s, r * 0.6f, 2 * s, 255, 255, 255);
            box(cx - s, cy - r, 2 * s, r * 0.6f, 255, 255, 255);
            box(cx - s, cy + r * 0.4f, 2 * s, r * 0.6f, 255, 255, 255);
        }
    }
}
