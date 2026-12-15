/* themeuser.c: see themeuser.h. */
#include "themeuser.h"
#include "i18n.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static float lin(int c) { float x = c / 255.0f; return x <= 0.04045f ? x / 12.92f : powf((x + 0.055f) / 1.055f, 2.4f); }
static float lum(uint32_t c) { return 0.2126f * lin(c >> 16 & 255) + 0.7152f * lin(c >> 8 & 255) + 0.0722f * lin(c & 255); }
float tu_contrast(uint32_t a, uint32_t b)
{
    float x = lum(a), y = lum(b);
    return x > y ? (x + 0.05f) / (y + 0.05f) : (y + 0.05f) / (x + 0.05f);
}
static int grey_of(uint32_t c)                                  /* sRGB grey of the same luminance */
{
    float y = lum(c), v = y <= 0.0031308f ? 12.92f * y : 1.055f * powf(y, 1 / 2.4f) - 0.055f;
    return (int)(255 * v + 0.5f);
}
static uint32_t mix(uint32_t a, uint32_t b, float t)            /* a towards b */
{
    uint32_t r = 0;
    for (int s = 16; s >= 0; s -= 8) {
        int x = a >> s & 255, y = b >> s & 255;
        r |= (uint32_t)(x + (y - x) * t + 0.5f) << s;
    }
    return r;
}
static uint32_t to_grey(uint32_t c, int g)                      /* same hue, brought to grey g (towards white or black) */
{
    g = g < 0 ? 0 : g > 255 ? 255 : g;
    uint32_t end = g > grey_of(c) ? 0xFFFFFF : 0x000000;
    float lo = 0, hi = 1;
    for (int i = 0; i < 12; i++) {
        float m = (lo + hi) / 2;
        int v = grey_of(mix(c, end, m));
        if (end ? v < g : v > g) lo = m; else hi = m;
    }
    return mix(c, end, hi);
}
static int is_light(uint32_t bg) { return tu_contrast(bg, 0x000000) > tu_contrast(bg, 0xFFFFFF); }

static void derive_text2(thuser_t *u)
{
    uint32_t t2 = u->c[TK_TX];
    for (float m = 0.34f; m >= 0; m -= 0.04f) {                 /* the most attenuated one that stays readable on the three backgrounds */
        t2 = mix(u->c[TK_TX], u->c[TK_BG], m);
        if (tu_contrast(t2, u->c[TK_BG]) >= 4.5f && tu_contrast(t2, u->c[TK_SF]) >= 4.5f && tu_contrast(t2, u->c[TK_SFHI]) >= 4.5f) break;
    }
    u->c[TK_TX2] = t2;
}
void tu_derive(thuser_t *u, int token)
{
    uint32_t bg = u->c[TK_BG];
    if (token == TK_BG) {
        int g = grey_of(bg);
        if (is_light(bg)) {
            u->c[TK_SF] = to_grey(bg, g <= 243 ? g + 12 : g - 8);
            u->c[TK_SFHI] = to_grey(bg, g - 16);
            u->c[TK_SEP] = to_grey(bg, g - 38);
        } else {
            u->c[TK_SF] = to_grey(bg, g + 12);
            u->c[TK_SFHI] = to_grey(bg, g + 27);
            u->c[TK_SEP] = to_grey(bg, g + 46);
        }
        if (tu_contrast(u->c[TK_TX], bg) < 4.5f) u->c[TK_TX] = is_light(bg) ? 0x161616 : 0xF0F0F2;
        if (tu_contrast(u->c[TK_TX], bg) < 4.5f) u->c[TK_TX] = is_light(bg) ? 0x000000 : 0xFFFFFF;     /* background of medium brightness */
        if (tu_contrast(u->c[TK_ERR], bg) < 4.5f) u->c[TK_ERR] = is_light(bg) ? 0x96303A : 0xF77A74;
        derive_text2(u);
    } else if (token == TK_TX) {
        derive_text2(u);
    } else if (token == TK_ACC) {
        int g = grey_of(u->c[TK_ACC]);
        u->c[TK_ACCPR] = to_grey(u->c[TK_ACC], g >= 60 ? g - 22 : g + 28);
    }
}
void tu_from_theme(const hb_theme_t *t, thuser_t *u)
{
    const uint32_t c[TK_N] = {t->bg, t->surface, t->surface_hi, t->text, t->text2, t->accent, t->accent_pressed, t->sep, t->error};
    memcpy(u->c, c, sizeof c);
    snprintf(u->name, sizeof u->name, "%s", t->name);
}
void tu_blank(thuser_t *u)
{
    memset(u, 0, sizeof *u);
    u->c[TK_BG] = 0xF3F2EF; u->c[TK_TX] = 0x161616; u->c[TK_ACC] = 0x2B63C6; u->c[TK_ERR] = 0x96303A;
    tu_derive(u, TK_BG);
    tu_derive(u, TK_ACC);
}
void tu_to_theme(const thuser_t *u, hb_theme_t *t)
{
    /* text laid on the accent: the background or the text, whichever contrasts best; otherwise white or black */
    uint32_t cand[4] = {u->c[TK_BG], u->c[TK_TX], 0xFFFFFF, 0x101010}, on = cand[0];
    float best = 0;
    for (int i = 0; i < 4; i++) {
        float a = tu_contrast(cand[i], u->c[TK_ACC]), b = tu_contrast(cand[i], u->c[TK_ACCPR]), m = a < b ? a : b;
        if (m > best) { best = m; on = cand[i]; }
        if (i == 1 && best >= 3.0f) break;
    }
    *t = (hb_theme_t){"perso", u->name, u->c[TK_BG], u->c[TK_SF], u->c[TK_SFHI], u->c[TK_TX], u->c[TK_TX2], u->c[TK_ACC],
                      u->c[TK_ACCPR], u->c[TK_SEP], u->c[TK_ERR], on, u->c[TK_ACC], u->c[TK_ACCPR]};
}
const char *tu_warning(const thuser_t *u, int *blocking)
{
    float tx = 21, tx2 = 21;
    for (int k = TK_BG; k <= TK_SFHI; k++) {
        float a = tu_contrast(u->c[TK_TX], u->c[k]), b = tu_contrast(u->c[TK_TX2], u->c[k]);
        if (a < tx) tx = a;
        if (b < tx2) tx2 = b;
    }
    *blocking = tx < 2.5f;
    if (*blocking) return N_("Texte illisible sur le fond");
    if (tx < 4.5f) return N_("Texte peu lisible sur un des fonds");
    if (tx2 < 4.5f) return N_("Texte secondaire peu lisible");
    if (tu_contrast(u->c[TK_ACC], u->c[TK_BG]) < 3.0f) return N_("Accent peu visible sur le fond");
    return NULL;
}
uint32_t tu_hsv(float h, float s, float v)
{
    h = fmodf(h < 0 ? h + 360 : h, 360) / 60;
    int i = (int)h;
    float f = h - i, p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f)), r, g, b;
    switch (i) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q;
    }
    return (uint32_t)(r * 255 + 0.5f) << 16 | (uint32_t)(g * 255 + 0.5f) << 8 | (uint32_t)(b * 255 + 0.5f);
}
void tu_to_hsv(uint32_t c, float *h, float *s, float *v)
{
    float r = (c >> 16 & 255) / 255.0f, g = (c >> 8 & 255) / 255.0f, b = (c & 255) / 255.0f;
    float mx = fmaxf(r, fmaxf(g, b)), mn = fminf(r, fminf(g, b)), d = mx - mn;
    *v = mx;
    *s = mx > 0 ? d / mx : 0;
    if (d <= 0) { *h = 0; return; }
    float x = mx == r ? (g - b) / d + (g < b ? 6 : 0) : mx == g ? (b - r) / d + 2 : (r - g) / d + 4;
    *h = x * 60;
}
/* file: "HBTHEMES 1", then per line the 9 colours in hexadecimal and the name */
int tu_load(const char *path, thuser_t *out, int max)
{
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char l[256];
    int n = 0;
    if (!fgets(l, sizeof l, f) || strncmp(l, "HBTHEMES 1", 10)) { fclose(f); return 0; }
    while (n < max && fgets(l, sizeof l, f)) {
        thuser_t u;
        memset(&u, 0, sizeof u);
        char *p = l;
        int k;
        for (k = 0; k < TK_N; k++) {
            char *e;
            unsigned long v = strtoul(p, &e, 16);
            if (e == p || v > 0xFFFFFF) break;
            u.c[k] = (uint32_t)v;
            p = e;
        }
        if (k < TK_N || *p != ' ') continue;
        p++;
        p[strcspn(p, "\r\n")] = 0;
        if (!*p) continue;
        snprintf(u.name, sizeof u.name, "%s", p);
        out[n++] = u;
    }
    fclose(f);
    return n;
}
int tu_save(const char *path, const thuser_t *u, int n)
{
    char tmp[200];
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fprintf(f, "HBTHEMES 1\n");
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < TK_N; k++) fprintf(f, "%06X ", (unsigned)u[i].c[k]);
        fprintf(f, "%s\n", u[i].name);
    }
    fflush(f);
    fsync(fileno(f));
    int e = ferror(f);
    fclose(f);
    if (e || rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}
