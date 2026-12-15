/* pngrow.c : voir pngrow.h. « Inflate » a fenetre de 32 Ko (RFC 1951), filtres PNG sur deux lignes, moyenne dans des cumuls. */
#include "pngrow.h"
#include <stdlib.h>
#include <string.h>

#define MAX_PIX 40000000L          /* au-dela : trop long a decoder sur l'appareil */
#define WIN 32768
#define FAST 10

typedef struct { uint16_t fast[1 << FAST]; uint16_t count[16], sym[288]; } huff_t;   /* fast : symbole << 4 | longueur ; 0 = code long */
typedef struct {
    const uint8_t *p, *end;        /* donnees du bloc IDAT en cours */
    const uint8_t *next, *lim;     /* suite du fichier */
    uint32_t bits;
    int nb, over;                  /* over : octets lus apres la fin */
    huff_t hl, hd;
    uint8_t win[WIN];
    /* image */
    int w, h, depth, ct, ch, bpp, k, ow, oh, y, oy, npal, done;
    size_t rowlen, fill;
    uint8_t *cur, *prev, *out;
    uint32_t *acc;
    uint8_t pal[256][3];
    int has_trns;
    uint16_t trns[3];
} png_t;

static uint32_t be32(const uint8_t *b) { return (uint32_t)b[0] << 24 | (uint32_t)b[1] << 16 | (uint32_t)b[2] << 8 | b[3]; }

static int next_idat(png_t *z)
{
    while (z->lim - z->next >= 12) {
        uint32_t n = be32(z->next);
        const uint8_t *d = z->next + 8;
        if (memcmp(z->next + 4, "IDAT", 4) || n > (size_t)(z->lim - d)) return 0;
        z->p = d;
        z->end = d + n;
        z->next = (size_t)(z->lim - z->end) >= 4 ? z->end + 4 : z->lim;
        if (n) return 1;
    }
    return 0;
}
static void refill(png_t *z)
{
    while (z->nb <= 24) {
        if (z->p == z->end && !next_idat(z)) { z->over++; z->nb += 8; continue; }     /* zeros apres la fin ; over borne l'abus */
        z->bits |= (uint32_t)*z->p++ << z->nb;
        z->nb += 8;
    }
}
static unsigned get(png_t *z, int n)       /* n <= 16 */
{
    if (z->nb < n) refill(z);
    unsigned v = z->bits & ((1u << n) - 1);
    z->bits >>= n;
    z->nb -= n;
    return v;
}
static int mk_huff(huff_t *h, const uint8_t *len, int n)
{
    uint16_t off[16], code[16];
    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->count[len[i]]++;
    h->count[0] = 0;
    int left = 1;
    for (int i = 1; i < 16; i++) { left = left * 2 - h->count[i]; if (left < 0) return 0; }
    off[1] = 0;
    unsigned c = 0;
    for (int i = 1; i < 16; i++) { c = (c + h->count[i - 1]) << 1; code[i] = c; if (i < 15) off[i + 1] = off[i] + h->count[i]; }
    for (int i = 0; i < n; i++) {
        int l = len[i];
        if (!l) continue;
        h->sym[off[l]++] = i;
        unsigned v = code[l]++, r = 0;
        if (l > FAST) continue;
        for (int b = 0; b < l; b++) r |= (v >> b & 1) << (l - 1 - b);
        for (; r < 1 << FAST; r += 1u << l) h->fast[r] = i << 4 | l;
    }
    return 1;
}
static int dec(png_t *z, const huff_t *h)
{
    if (z->nb < 15) refill(z);
    unsigned f = h->fast[z->bits & ((1 << FAST) - 1)];
    if (f) { z->bits >>= f & 15; z->nb -= f & 15; return f >> 4; }
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= z->bits & 1;
        z->bits >>= 1;
        z->nb--;
        int c = h->count[l];
        if (code - first < c) return h->sym[index + code - first];
        index += c;
        first = (first + c) << 1;
        code <<= 1;
    }
    return -1;
}

/* ---------------------------------------------------------------------------------------------- lignes */
static int unfilter(png_t *z)
{
    uint8_t *c = z->cur + 1, *p = z->prev + 1;
    size_t n = z->rowlen - 1, b = z->bpp;
    switch (z->cur[0]) {
    case 0: break;
    case 1: for (size_t i = b; i < n; i++) c[i] += c[i - b]; break;
    case 2: for (size_t i = 0; i < n; i++) c[i] += p[i]; break;
    case 3:
        for (size_t i = 0; i < b && i < n; i++) c[i] += p[i] >> 1;
        for (size_t i = b; i < n; i++) c[i] += (c[i - b] + p[i]) >> 1;
        break;
    case 4:
        for (size_t i = 0; i < b && i < n; i++) c[i] += p[i];
        for (size_t i = b; i < n; i++) {
            int A = c[i - b], B = p[i], C = p[i - b], pa = B - C, pb = A - C, pc = pa + pb;
            if (pa < 0) pa = -pa;
            if (pb < 0) pb = -pb;
            if (pc < 0) pc = -pc;
            c[i] += pa <= pb && pa <= pc ? A : pb <= pc ? B : C;
        }
        break;
    default: return 0;
    }
    return 1;
}
static void pixel(const png_t *z, const uint8_t *c, int x, uint8_t *o)
{
    if (z->depth < 8) {
        int v = c[(size_t)x * z->depth >> 3] >> (8 - z->depth - (x * z->depth & 7)) & ((1 << z->depth) - 1);
        if (z->ct == 3) { memcpy(o, z->pal[v], 3); return; }
        o[0] = o[1] = o[2] = z->has_trns && v == z->trns[0] ? 0 : v * 255 / ((1 << z->depth) - 1);
        return;
    }
    if (z->ct == 3) { memcpy(o, z->pal[c[x]], 3); return; }
    int s = z->depth >> 3;                         /* 16 bits : l'octet fort suffit */
    const uint8_t *q = c + (size_t)x * z->ch * s;
    int col = z->ch >= 3, a = 255;
    o[0] = q[0]; o[1] = col ? q[s] : q[0]; o[2] = col ? q[2 * s] : q[0];
    if (z->ct & 4) a = q[(z->ch - 1) * s];
    else if (z->has_trns) {
        a = 0;
        for (int i = 0; i < z->ch; i++) if ((s == 2 ? q[2 * i] << 8 | q[2 * i + 1] : q[i]) != z->trns[i]) a = 255;
    }
    if (a != 255) for (int i = 0; i < 3; i++) o[i] = (o[i] * a + 127) / 255;
}
static int row(png_t *z)                           /* une ligne complete est dans cur */
{
    if (!unfilter(z)) return 0;
    const uint8_t *c = z->cur + 1;
    uint32_t *a = z->acc;
    int k = z->k, plain = z->depth == 8 && z->ct == 2 && !z->has_trns;
    for (int ox = 0, x = 0; ox < z->ow; ox++, a += 3) {
        uint32_t r = 0, g = 0, b = 0;
        if (plain) for (const uint8_t *q = c + (size_t)x * 3, *e = q + k * 3; q < e; q += 3) { r += q[0]; g += q[1]; b += q[2]; }
        else for (int i = 0; i < k; i++) { uint8_t o[3]; pixel(z, c, x + i, o); r += o[0]; g += o[1]; b += o[2]; }
        x += k;
        a[0] += r; a[1] += g; a[2] += b;
    }
    if (++z->y % k == 0) {
        uint8_t *o = z->out + (size_t)z->oy * z->ow * 3;
        uint32_t n = (uint32_t)k * k, half = n / 2;
        for (int i = 0; i < z->ow * 3; i++) o[i] = (z->acc[i] + half) / n;
        memset(z->acc, 0, (size_t)z->ow * 3 * sizeof *z->acc);
        if (++z->oy == z->oh) z->done = 1;         /* le reste (moins de k lignes) ne sert pas */
    }
    uint8_t *t = z->cur; z->cur = z->prev; z->prev = t;
    z->fill = 0;
    return 1;
}
static int sink(png_t *z, const uint8_t *b, size_t n)
{
    while (n && !z->done) {
        size_t m = z->rowlen - z->fill;
        if (m > n) m = n;
        memcpy(z->cur + z->fill, b, m);
        z->fill += m; b += m; n -= m;
        if (z->fill == z->rowlen && !row(z)) return 0;
    }
    return 1;
}

/* ---------------------------------------------------------------------------------------------- inflate */
static int inflate_all(png_t *z)
{
    static const uint16_t lb[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const uint8_t le[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const uint16_t db[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const uint8_t de[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static const uint8_t ord[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    unsigned wp = 0, cmf = get(z, 8), flg = get(z, 8);
    size_t total = 0;
    int last = 0;
    if ((cmf & 15) != 8 || (cmf << 8 | flg) % 31 || (flg & 32)) return 0;
#define PUT(v) do { z->win[wp++] = (v); if (wp == WIN) { wp = 0; total += WIN; if (!sink(z, z->win, WIN)) return 0; if (z->done) return 1; } } while (0)
    while (!last) {
        last = get(z, 1);
        int type = get(z, 2);
        if (type == 0) {
            get(z, z->nb & 7);
            unsigned n = get(z, 16), c = get(z, 16);
            if ((n ^ c) != 0xFFFF) return 0;
            while (n--) { PUT(get(z, 8)); if (z->over > 8) return 0; }
            continue;
        }
        if (type == 3) return 0;
        uint8_t len[320];
        if (type == 1) {
            memset(len, 8, 144); memset(len + 144, 9, 112); memset(len + 256, 7, 24); memset(len + 280, 8, 8);
            if (!mk_huff(&z->hl, len, 288)) return 0;
            memset(len, 5, 30);
            if (!mk_huff(&z->hd, len, 30)) return 0;
        } else {
            int nl = get(z, 5) + 257, nd = get(z, 5) + 1, nc = get(z, 4) + 4, i = 0;
            if (nl > 286 || nd > 30) return 0;
            memset(len, 0, 19);
            for (int j = 0; j < nc; j++) len[ord[j]] = get(z, 3);
            if (!mk_huff(&z->hl, len, 19)) return 0;
            while (i < nl + nd) {
                int s = dec(z, &z->hl), r, v = 0;
                if (s < 0 || z->over > 8) return 0;
                if (s < 16) { len[i++] = s; continue; }
                if (s == 16) { if (!i) return 0; v = len[i - 1]; r = 3 + get(z, 2); }
                else r = s == 17 ? 3 + get(z, 3) : 11 + get(z, 7);
                if (i + r > nl + nd) return 0;
                while (r--) len[i++] = v;
            }
            if (!mk_huff(&z->hd, len + nl, nd) || !mk_huff(&z->hl, len, nl)) return 0;
        }
        for (;;) {
            int s = dec(z, &z->hl);
            if (s < 0 || z->over > 8) return 0;
            if (s < 256) { PUT(s); continue; }
            if (s == 256) break;
            if ((s -= 257) > 28) return 0;
            int n = lb[s] + get(z, le[s]), d = dec(z, &z->hd);
            if (d < 0 || d > 29) return 0;
            unsigned dist = db[d] + get(z, de[d]);
            if (dist > total + wp) return 0;
            while (n--) { uint8_t v = z->win[(wp - dist) & (WIN - 1)]; PUT(v); }
        }
    }
#undef PUT
    return sink(z, z->win, wp) && z->done;
}

uint8_t *png_decode_scaled(const uint8_t *img, size_t len, int min_side, size_t max_out, int *w, int *h)
{
    static const uint8_t sig[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    if (len < 57 || memcmp(img, sig, 8) || be32(img + 8) != 13 || memcmp(img + 12, "IHDR", 4)) return NULL;
    uint32_t W = be32(img + 16), H = be32(img + 20);
    int depth = img[24], ct = img[25];
    if (!W || !H || W > 65535 || H > 65535 || (long long)W * H > MAX_PIX || img[26] || img[27] || img[28]) return NULL;
    if (ct == 0 ? depth != 1 && depth != 2 && depth != 4 && depth != 8 && depth != 16 : ct == 3 ? depth != 1 && depth != 2 && depth != 4 && depth != 8
        : (ct != 2 && ct != 4 && ct != 6) || (depth != 8 && depth != 16)) return NULL;
    int side = W < H ? W : H, k = min_side > 0 ? side / min_side : 1;
    if (k < 1) k = 1;
    size_t ow = W / k, oh = H / k;
    if (ow * oh * 3 > max_out) return NULL;
    png_t *z = calloc(1, sizeof *z);
    if (!z) return NULL;
    z->w = W; z->h = H; z->depth = depth; z->ct = ct; z->k = k; z->ow = ow; z->oh = oh;
    z->ch = ct == 2 ? 3 : ct == 4 ? 2 : ct == 6 ? 4 : 1;
    z->bpp = (z->ch * depth + 7) / 8;
    z->rowlen = ((size_t)W * z->ch * depth + 7) / 8 + 1;
    z->next = img + 33;
    z->lim = img + len;
    int ok = 0;
    while (z->lim - z->next >= 12) {                /* PLTE et tRNS precedent toujours IDAT */
        uint32_t n = be32(z->next);
        const uint8_t *t = z->next + 4, *d = z->next + 8;
        if (n > (size_t)(z->lim - d) - 4 && memcmp(t, "IDAT", 4)) break;
        if (!memcmp(t, "IDAT", 4)) { ok = ct != 3 || z->npal; break; }
        if (!memcmp(t, "PLTE", 4) && n <= 768) { memcpy(z->pal, d, n / 3 * 3); z->npal = n / 3; }
        if (!memcmp(t, "tRNS", 4)) {
            if (ct == 3) { for (uint32_t i = 0; i < n && i < 256; i++) for (int j = 0; j < 3; j++) z->pal[i][j] = (z->pal[i][j] * d[i] + 127) / 255; }
            else if (!(ct & 4) && n >= (uint32_t)z->ch * 2) { z->has_trns = 1; for (int i = 0; i < z->ch; i++) z->trns[i] = d[2 * i] << 8 | d[2 * i + 1]; }
        }
        z->next = d + n + 4;
    }
    if (ok) {
        z->cur = calloc(1, z->rowlen);
        z->prev = calloc(1, z->rowlen);
        z->acc = calloc(ow * 3, sizeof *z->acc);
        z->out = malloc(ow * oh * 3);
        ok = z->cur && z->prev && z->acc && z->out && inflate_all(z);
    }
    uint8_t *out = z->out;
    if (!ok) { free(out); out = NULL; }
    free(z->cur); free(z->prev); free(z->acc); free(z);
    if (out) { *w = ow; *h = oh; }
    return out;
}
