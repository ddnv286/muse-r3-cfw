/* picfit.c : voir picfit.h. Moyenne de zone en reduction, interpolation en agrandissement, tramage ordonne vers 565. */
#include "picfit.h"
#include <stddef.h>

static const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
static uint16_t pack(int r, int g, int b, int x, int y)
{
    int t = BAYER[y & 3][x & 3];                     /* 0..15 : jusqu'a un pas de 5 bits (8) ou de 6 bits (4) */
    r += t >> 1; g += t >> 2; b += t >> 1;
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

/* couleur d'un bord de n pixels espaces de `step` octets : 1 et sa moyenne s'il est uni */
static int edge(const uint8_t *p, int n, ptrdiff_t step, int c[3])
{
    int lo[3] = {255, 255, 255}, hi[3] = {0, 0, 0};
    long s[3] = {0, 0, 0};
    for (int i = 0; i < n; i++, p += step)
        for (int k = 0; k < 3; k++) {
            if (p[k] < lo[k]) lo[k] = p[k];
            if (p[k] > hi[k]) hi[k] = p[k];
            s[k] += p[k];
        }
    for (int k = 0; k < 3; k++) {
        c[k] = (int)(s[k] / n);
        if (hi[k] - lo[k] > 24) { c[0] = c[1] = c[2] = 0; return 0; }
    }
    return 1;
}

void pic_fit(const uint8_t *rgb, int w, int h, uint16_t *out, int W, int H)
{
    /* zone source (sx, sy, sw, sh) -> zone cible (dx, dy, dw, dh) */
    int sx = 0, sy = 0, sw = w, sh = h, dx = 0, dy = 0, dw = W, dh = H;
    int64_t a = (int64_t)w * H, b = (int64_t)h * W;              /* a > b : image plus large que l'ecran */
    if (a > b ? 3 * b < 2 * a : 20 * a < 9 * b) {                /* entiere */
        if (a > b) { dh = (int)((int64_t)h * W / w); if (dh < 1) dh = 1; dy = (H - dh) / 2; }
        else { dw = (int)((int64_t)w * H / h); if (dw < 1) dw = 1; dx = (W - dw) / 2; }
    } else if (a > b) { sw = (int)((int64_t)h * W / H); if (sw < 1) sw = 1; sx = (w - sw) / 2; }
    else { sh = (int)((int64_t)w * H / W); if (sh < 1) sh = 1; sy = (h - sh) / 2; }

    int c0[3], c1[3];                                            /* bandes : haut / bas, ou gauche / droite */
    if (dh < H) { edge(rgb, w, 3, c0); edge(rgb + (size_t)(h - 1) * w * 3, w, 3, c1); }
    else { edge(rgb, h, (ptrdiff_t)w * 3, c0); edge(rgb + (size_t)(w - 1) * 3, h, (ptrdiff_t)w * 3, c1); }

    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            uint16_t *o = out + (size_t)y * W + x;
            int px = x - dx, py = y - dy;
            if (px < 0 || py < 0 || px >= dw || py >= dh) {
                const int *c = px < 0 || py < 0 ? c0 : c1;
                *o = pack(c[0], c[1], c[2], x, y);
                continue;
            }
            if (sw >= dw) {                                      /* reduction : moyenne, 4 x 4 points au plus */
                int x0 = sx + (int)((int64_t)px * sw / dw), x1 = sx + (int)((int64_t)(px + 1) * sw / dw);
                int y0 = sy + (int)((int64_t)py * sh / dh), y1 = sy + (int)((int64_t)(py + 1) * sh / dh);
                if (x1 <= x0) x1 = x0 + 1;
                if (y1 <= y0) y1 = y0 + 1;
                int ax = (x1 - x0 + 3) / 4, ay = (y1 - y0 + 3) / 4;
                int r = 0, g = 0, l = 0, n = 0;
                for (int yy = y0; yy < y1 && yy < h; yy += ay)
                    for (int xx = x0; xx < x1 && xx < w; xx += ax) {
                        const uint8_t *p = rgb + ((size_t)yy * w + xx) * 3;
                        r += p[0]; g += p[1]; l += p[2]; n++;
                    }
                if (!n) n = 1;
                *o = pack(r / n, g / n, l / n, x, y);
            } else {                                             /* agrandissement : interpolation, en 1/256 */
                int64_t fx = ((int64_t)(2 * px + 1) * sw * 128) / dw - 128, fy = ((int64_t)(2 * py + 1) * sh * 128) / dh - 128;
                if (fx < 0) fx = 0;
                if (fy < 0) fy = 0;
                int x0 = (int)(fx >> 8), y0 = (int)(fy >> 8), u = (int)(fx & 255), v = (int)(fy & 255);
                int x1 = x0 + 1 < sw ? x0 + 1 : sw - 1, y1 = y0 + 1 < sh ? y0 + 1 : sh - 1;
                if (x0 > sw - 1) x0 = sw - 1;
                if (y0 > sh - 1) y0 = sh - 1;
                const uint8_t *p = rgb + ((size_t)(sy + y0) * w + sx) * 3, *q = rgb + ((size_t)(sy + y1) * w + sx) * 3;
                int c[3];
                for (int k = 0; k < 3; k++)
                    c[k] = ((p[x0 * 3 + k] * (256 - u) + p[x1 * 3 + k] * u) * (256 - v) + (q[x0 * 3 + k] * (256 - u) + q[x1 * 3 + k] * u) * v) >> 16;
                *o = pack(c[0], c[1], c[2], x, y);
            }
        }
}

void pic_up565(const uint16_t *s, int sw, uint16_t *d, int dw)
{
    for (int y = 0; y < dw; y++) {
        int fy = (2 * y + 1) * sw * 128 / dw - 128;
        if (fy < 0) fy = 0;
        int y0 = fy >> 8, v = fy & 255, y1 = y0 + 1 < sw ? y0 + 1 : sw - 1;
        for (int x = 0; x < dw; x++) {
            int fx = (2 * x + 1) * sw * 128 / dw - 128;
            if (fx < 0) fx = 0;
            int x0 = fx >> 8, u = fx & 255, x1 = x0 + 1 < sw ? x0 + 1 : sw - 1;
            unsigned p[4] = {s[y0 * sw + x0], s[y0 * sw + x1], s[y1 * sw + x0], s[y1 * sw + x1]};
            int k[4] = {(256 - u) * (256 - v), u * (256 - v), (256 - u) * v, u * v}, r = 0, g = 0, b = 0;
            for (int i = 0; i < 4; i++) {
                r += (int)(p[i] >> 11) * k[i]; g += (int)(p[i] >> 5 & 63) * k[i]; b += (int)(p[i] & 31) * k[i];
            }
            d[y * dw + x] = pack((r * 255 / 31) >> 16, (g >> 8) * 255 / 63 >> 8, (b * 255 / 31) >> 16, x, y);
        }
    }
}
