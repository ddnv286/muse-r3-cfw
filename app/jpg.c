/* jpg.c : voir jpg.h */
#include <stdlib.h>
#include <string.h>
#include "jpg.h"
#include "tjpgd/tjpgd.h"

#define JPG_MAX_SIDE 8192

typedef struct { const uint8_t *p; size_t n, off; uint8_t *out; int w, h; } src_t;

static size_t in_cb(JDEC *jd, uint8_t *buf, size_t n)
{
    src_t *s = jd->device;
    if (n > s->n - s->off) n = s->n - s->off;
    if (buf) memcpy(buf, s->p + s->off, n);
    s->off += n;
    return n;
}
static int out_cb(JDEC *jd, void *bitmap, JRECT *r)
{
    src_t *s = jd->device;
    const uint8_t *p = bitmap;                  /* la copie de LVGL sort les pixels dans l'ordre B, V, R */
    int rw = r->right - r->left + 1;
    for (int y = r->top; y <= r->bottom; y++, p += rw * 3) {
        if (y >= s->h) break;
        uint8_t *d = s->out + ((size_t)y * s->w + r->left) * 3;
        for (int x = 0; x < rw && r->left + x < s->w; x++, d += 3) { d[0] = p[3 * x + 2]; d[1] = p[3 * x + 1]; d[2] = p[3 * x]; }
    }
    return 1;
}
/* ----------------------------------------------------------------------------------------------------------------------------
 * JPEG progressif reduit : on ne garde que la composante continue (1/8) ou les 4 plus basses frequences (1/4) de chaque bloc.
 * Les passes d'affinage des hautes frequences sont ignorees (effet de l'ordre d'un niveau de gris sur une vignette).
 * Memoire : 2 ou 8 octets par bloc 8x8 au lieu de 9 octets par pixel avec stb_image. */
typedef struct { uint16_t count[17]; uint8_t val[256]; int ok; } huff_t;
typedef struct { int id, h, v, q, bw, bh, sw, sh; int16_t *c; int pred, td, ta, have_dc; } comp_t;
typedef struct { const uint8_t *p; size_t n, off; uint32_t acc; int bits, stop; } bits_t;

static int bit(bits_t *b)
{
    if (!b->bits) {
        uint32_t c = 0;
        if (!b->stop && b->off < b->n) {
            c = b->p[b->off];
            if (c == 0xFF) {
                if (b->off + 1 < b->n && b->p[b->off + 1] == 0) b->off += 2;
                else { b->stop = 1; c = 0; }                      /* marqueur : le flux de la passe est fini */
            } else b->off++;
        }
        b->acc = c;
        b->bits = 8;
    }
    return (b->acc >> --b->bits) & 1;
}
static int receive(bits_t *b, int n) { int v = 0; while (n--) v = (v << 1) | bit(b); return v; }
static int extend(int v, int s) { return s && v < (1 << (s - 1)) ? v - (1 << s) + 1 : v; }
static int symbol(bits_t *b, const huff_t *h)
{
    int code = 0, first = 0, index = 0;
    for (int l = 1; l <= 16; l++) {
        code |= bit(b);
        int cnt = h->count[l];
        if (code - first < cnt) return h->val[(index + code - first) & 255];
        index += cnt;
        first = (first + cnt) << 1;
        code <<= 1;
    }
    return -1;
}
static int clip(int v) { return v < 0 ? 0 : v > 255 ? 255 : v; }

static uint8_t *progressive(const uint8_t *p, size_t n, int min_side, int *ow, int *oh)
{
    huff_t *huff = calloc(8, sizeof *huff);                       /* [classe 0 = DC, 1 = AC][4 tables] */
    comp_t cp[3];
    uint16_t qt[4][5];                                            /* 5 premiers coefficients (ordre zigzag) de chaque table */
    int W = 0, H = 0, nc = 0, hmax = 1, vmax = 1, mcux = 0, mcuy = 0, ri = 0, dc_only = 0;
    uint8_t *out = NULL;
    memset(cp, 0, sizeof cp);
    memset(qt, 0, sizeof qt);
    if (!huff) return NULL;
    size_t off = 2;
    while (off + 4 <= n) {
        if (p[off] != 0xFF) { off++; continue; }
        int m = p[off + 1];
        if (m == 0xFF) { off++; continue; }
        if (m == 0x00 || m == 0x01 || (m >= 0xD0 && m <= 0xD8)) { off += 2; continue; }
        if (m == 0xD9) break;
        size_t len = ((size_t)p[off + 2] << 8) | p[off + 3];
        if (len < 2 || off + 2 + len > n) break;
        const uint8_t *s = p + off + 4;
        size_t sl = len - 2;
        off += 2 + len;
        if (m == 0xDB) {                                          /* DQT */
            for (size_t i = 0; i < sl;) {
                int pq = s[i] >> 4, tq = s[i] & 15;
                size_t sz = 1 + 64 * (pq ? 2 : 1);
                if (tq > 3 || i + sz > sl) goto done;
                for (int k = 0; k < 5; k++) qt[tq][k] = pq ? (uint16_t)((s[i + 1 + 2 * k] << 8) | s[i + 2 + 2 * k]) : s[i + 1 + k];
                i += sz;
            }
        } else if (m == 0xC4) {                                   /* DHT */
            for (size_t i = 0; i + 17 <= sl;) {
                int tc = s[i] >> 4, th = s[i] & 15, total = 0;
                if (tc > 1 || th > 3) goto done;
                huff_t *h = &huff[tc * 4 + th];
                for (int l = 1; l <= 16; l++) { h->count[l] = s[i + l]; total += s[i + l]; }
                if (total > 256 || i + 17 + total > sl) goto done;
                memcpy(h->val, s + i + 17, total);
                h->ok = 1;
                i += 17 + total;
            }
        } else if (m == 0xC2) {                                   /* SOF2 */
            if (nc || sl < 6 || s[0] != 8) goto done;
            H = (s[1] << 8) | s[2];
            W = (s[3] << 8) | s[4];
            nc = s[5];
            if ((nc != 1 && nc != 3) || sl < 6 + 3 * (size_t)nc || W < 16 || H < 16 || W > JPG_MAX_SIDE || H > JPG_MAX_SIDE) goto done;
            for (int i = 0; i < nc; i++) {
                cp[i].id = s[6 + 3 * i];
                cp[i].h = s[7 + 3 * i] >> 4;
                cp[i].v = s[7 + 3 * i] & 15;
                cp[i].q = s[8 + 3 * i] & 3;
                if (cp[i].h < 1 || cp[i].h > 4 || cp[i].v < 1 || cp[i].v > 4) goto done;
                if (cp[i].h > hmax) hmax = cp[i].h;
                if (cp[i].v > vmax) vmax = cp[i].v;
            }
            int side = W < H ? W : H;
            if ((side >> 2) < min_side * 3 / 4) goto done;        /* trop petite pour etre reduite : stb (elle coute peu) */
            if ((side >> 3) >= min_side) dc_only = 1;
            mcux = (W + 8 * hmax - 1) / (8 * hmax);
            mcuy = (H + 8 * vmax - 1) / (8 * vmax);
            for (int i = 0; i < nc; i++) {
                comp_t *c = &cp[i];
                c->bw = mcux * c->h;
                c->bh = mcuy * c->v;
                c->sw = ((W * c->h + hmax - 1) / hmax + 7) / 8;
                c->sh = ((H * c->v + vmax - 1) / vmax + 7) / 8;
                c->c = calloc((size_t)c->bw * c->bh, (dc_only ? 1 : 4) * sizeof(int16_t));
                if (!c->c) goto done;
            }
        } else if (m == 0xC0 || m == 0xC1 || (m >= 0xC3 && m <= 0xCF && m != 0xC8 && m != 0xCC)) {
            goto done;                                            /* pas un progressif Huffman */
        } else if (m == 0xDD) {
            if (sl >= 2) ri = (s[0] << 8) | s[1];
        } else if (m == 0xDA) {                                   /* SOS */
            if (!nc || sl < 1) goto done;
            int ns = s[0];
            if (ns < 1 || ns > nc || sl < 1 + 2 * (size_t)ns + 3) goto done;
            comp_t *sc[3];
            for (int i = 0; i < ns; i++) {
                sc[i] = NULL;
                for (int k = 0; k < nc; k++) if (cp[k].id == s[1 + 2 * i]) sc[i] = &cp[k];
                if (!sc[i]) goto done;
                sc[i]->td = s[2 + 2 * i] >> 4;
                sc[i]->ta = s[2 + 2 * i] & 15;
                if (sc[i]->td > 3 || sc[i]->ta > 3) goto done;
                sc[i]->pred = 0;
            }
            int ss = s[1 + 2 * ns], se = s[2 + 2 * ns], ah = s[3 + 2 * ns] >> 4, al = s[3 + 2 * ns] & 15;
            if (se > 63 || ss > se || al > 13) goto done;
            int want = ss == 0 || (!dc_only && ah == 0 && ss <= 4 && ns == 1);
            if (!want) continue;                                  /* donnees entropiques sautees par la recherche de marqueur */
            bits_t b = {p, n, off, 0, 0, 0};
            long total = ns > 1 ? (long)mcux * mcuy : (long)sc[0]->sw * sc[0]->sh, left = ri;
            int eob = 0, per = dc_only ? 1 : 4;
            for (long u = 0; u < total; u++) {
                if (ri && !left) {                                /* marqueur de reprise */
                    b.bits = 0;
                    b.stop = 0;
                    while (b.off + 1 < n && !(p[b.off] == 0xFF && p[b.off + 1] >= 0xD0 && p[b.off + 1] <= 0xD7)) b.off++;
                    b.off += 2;
                    for (int i = 0; i < ns; i++) sc[i]->pred = 0;
                    eob = 0;
                    left = ri;
                }
                left--;
                if (ss == 0) {
                    for (int i = 0; i < ns; i++) {
                        comp_t *c = sc[i];
                        int nh = ns > 1 ? c->h : 1, nv = ns > 1 ? c->v : 1;
                        long x0 = ns > 1 ? (u % mcux) * c->h : u % c->sw, y0 = ns > 1 ? (u / mcux) * c->v : u / c->sw;
                        for (int by = 0; by < nv; by++)
                            for (int bx = 0; bx < nh; bx++) {
                                int16_t *co = c->c + ((y0 + by) * c->bw + x0 + bx) * per;
                                if (ah == 0) {
                                    const huff_t *h = &huff[c->td];
                                    int t = h->ok ? symbol(&b, h) : -1;
                                    if (t < 0 || t > 15) goto done;
                                    c->pred += extend(receive(&b, t), t);
                                    co[0] = (int16_t)(c->pred * (1 << al));
                                } else if (bit(&b)) co[0] = (int16_t)(co[0] | (1 << al));
                            }
                    }
                } else {
                    comp_t *c = sc[0];
                    int16_t *co = c->c + ((u / c->sw) * c->bw + u % c->sw) * per;
                    const huff_t *h = &huff[4 + c->ta];
                    if (eob) { eob--; continue; }
                    for (int k = ss; k <= se; k++) {
                        int rs = h->ok ? symbol(&b, h) : -1;
                        if (rs < 0) goto done;
                        int r = rs >> 4, z = rs & 15;
                        if (z) {
                            k += r;
                            int v = extend(receive(&b, z), z) * (1 << al);
                            if (k == 1) co[1] = (int16_t)v;       /* zigzag 1 = frequence horizontale, 2 = verticale, 4 = les deux */
                            else if (k == 2) co[2] = (int16_t)v;
                            else if (k == 4) co[3] = (int16_t)v;
                        } else if (r != 15) {
                            eob = (1 << r) - 1 + receive(&b, r);
                            break;
                        } else k += 15;
                    }
                }
            }
            if (ss == 0 && ah == 0) for (int i = 0; i < ns; i++) sc[i]->have_dc = 1;
            off = b.off;
            if (dc_only) {
                int all = 1;
                for (int i = 0; i < nc; i++) all &= cp[i].have_dc;
                if (all) break;
            }
        }
    }
    if (!nc) goto done;
    for (int i = 0; i < nc; i++) if (!cp[i].have_dc) goto done;
    int sh = dc_only ? 3 : 2, per = dc_only ? 1 : 4, w = W >> sh, h = H >> sh;
    if (w < 1 || h < 1) goto done;
    out = malloc((size_t)w * h * 3);
    if (!out) goto done;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            int v[3] = {128, 128, 128};
            for (int i = 0; i < nc; i++) {
                const comp_t *c = &cp[i];
                int px = x * c->h / hmax, py = y * c->v / vmax;   /* position dans la composante a l'echelle de sortie */
                if (dc_only) {
                    const int16_t *co = c->c + (size_t)py * c->bw + px;
                    v[i] = clip((co[0] * qt[c->q][0] + (128 * 8 + 4)) >> 3);
                } else {
                    const int16_t *co = c->c + ((size_t)(py / 2) * c->bw + px / 2) * per;
                    int sx = px & 1 ? -1 : 1, sy = py & 1 ? -1 : 1;
                    int dc = co[0] * qt[c->q][0], fx = co[1] * qt[c->q][1], fy = co[2] * qt[c->q][2], fxy = co[3] * qt[c->q][4];
                    /* 0,906 = moyenne de la base DCT sur une moitie de bloc ; en 1/1024 : 928 et 841 pour le carre */
                    int s = dc * 1024 + sx * fx * 928 + sy * fy * 928 + sx * sy * fxy * 841;
                    v[i] = clip(((s >> 10) + (128 * 8 + 4)) >> 3);
                }
            }
            uint8_t *d = out + ((size_t)y * w + x) * 3;
            if (nc == 1) { d[0] = d[1] = d[2] = (uint8_t)v[0]; continue; }
            int cb = v[1] - 128, cr = v[2] - 128;
            d[0] = (uint8_t)clip(v[0] + ((91881 * cr) >> 16));
            d[1] = (uint8_t)clip(v[0] - ((22554 * cb + 46802 * cr) >> 16));
            d[2] = (uint8_t)clip(v[0] + ((116130 * cb) >> 16));
        }
    }
    *ow = w;
    *oh = h;
done:
    for (int i = 0; i < 3; i++) free(cp[i].c);
    free(huff);
    return out;
}

uint8_t *jpg_decode_scaled(const uint8_t *img, size_t len, int min_side, int *w, int *h)
{
    if (len < 4 || img[0] != 0xFF || img[1] != 0xD8) return NULL;
    src_t s = {img, len, 0, NULL, 0, 0};
    JDEC jd;
    static uint8_t pool[16384];                 /* un seul fil de decodage (cover.c) */
    if (jd_prepare(&jd, in_cb, pool, sizeof pool, &s) != JDR_OK) {          /* progressif : decodeur reduit ci-dessus */
        return progressive(img, len, min_side, w, h);
    }
    if (!jd.width || !jd.height || jd.width > JPG_MAX_SIDE || jd.height > JPG_MAX_SIDE) return NULL;
    int side = jd.width < jd.height ? jd.width : jd.height, sc = 0;
    while (sc < 3 && (side >> (sc + 1)) >= min_side) sc++;
    s.w = jd.width >> sc;
    s.h = jd.height >> sc;
    if (s.w < 1 || s.h < 1) return NULL;
    s.out = calloc((size_t)s.w * s.h, 3);
    if (!s.out) return NULL;
    if (jd_decomp(&jd, out_cb, (uint8_t)sc) != JDR_OK) { free(s.out); return NULL; }
    *w = s.w;
    *h = s.h;
    return s.out;
}
