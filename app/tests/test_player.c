/* test_player.c: host tests of volscale.c and mp3idx.c (make test-host).
 * MP3: layer III stream made here (valid side information, random data, bit reservoir used); a seek
 * guided by the index must return exactly the same samples as a continuous read from the start. */
#define DR_MP3_IMPLEMENTATION
#include "../../third_party/dr_libs/dr_mp3.h"
#include "mp3idx.h"
#include "volscale.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* -------------------------------------------------------------- volume */
static void t_volume(void)
{
    /* read from ot_devices.json: HDB 35 = 74, MDB = +12, LDB = +24 */
    for (int g = VG_LOW; g < VG_N; g++) for (int cap = 0; cap <= 90; cap += 30) {                          /* Bluetooth */
        CHECK(vs_bt_att(g, 100, cap) == cap && vs_bt_att(g, 0, cap) == 255 && vs_bt_pct(g, 255, cap) == 0 && vs_bt_pct(g, cap, cap) == 100, "bornes Bluetooth, plafond %d", cap);
        for (int p = 1; p <= 100; p++) CHECK(vs_bt_att(g, p, cap) <= vs_bt_att(g, p - 1, cap) && vs_bt_att(g, p, cap) < 255, "Bluetooth %d", p);
        int a = 255, n = 0;
        while (a > cap && n < 200) { int b = vs_bt_step(g, a, cap, 1); CHECK(b < a, "Vol+ Bluetooth bloque a %d", a); if (b >= a) break; a = b; n++; }
        CHECK(a == cap, "Vol+ Bluetooth jusqu'a 100 %%");
        while (a < 255 && n < 400) { int b = vs_bt_step(g, a, cap, -1); CHECK(b > a, "Vol- Bluetooth bloque a %d", a); if (b <= a) break; a = b; n++; }
        CHECK(a == 255, "Vol- Bluetooth jusqu'au silence");
    }
    CHECK(vs_bt_att(VG_LOW, 50, 0) == 50 && vs_bt_att(VG_MID, 50, 0) == 38 && vs_bt_att(VG_HIGH, 50, 0) == 25 && vs_bt_att(VG_LOW, 30, 0) == 84, "Bluetooth, 50 %% : -25, -19, -12.5 dB");
    for (int p = 1; p < 100; p++) CHECK(vs_bt_att(VG_HIGH, p, 0) <= vs_bt_att(VG_MID, p, 0) && vs_bt_att(VG_MID, p, 0) <= vs_bt_att(VG_LOW, p, 0), "Bluetooth : gain plus fort a %d %%", p);
    CHECK(vs_att(VG_HIGH, 35) == 74, "HDB 35 = %d", vs_att(VG_HIGH, 35));
    CHECK(vs_att(VG_MID, 35) == 86, "MDB 35 = %d", vs_att(VG_MID, 35));
    CHECK(vs_att(VG_LOW, 35) == 98, "LDB 35 = %d", vs_att(VG_LOW, 35));
    CHECK(vs_att(VG_HIGH, 100) == 0 && vs_att(VG_MID, 100) == 12 && vs_att(VG_LOW, 100) == 24, "100 %%");
    CHECK(vs_att(VG_HIGH, 1) == 176 && vs_att(VG_HIGH, 9) == 126 && vs_att(VG_HIGH, 44) == 56 && vs_att(VG_HIGH, 45) == 55, "reperes HDB");
    for (int g = 0; g < VG_N; g++) {
        CHECK(vs_att(g, 0) == 255, "silence");
        for (int p = 1; p <= 100; p++) CHECK(vs_att(g, p) < vs_att(g, p - 1), "croissance gain %d a %d", g, p);
        for (int cap = 0; cap <= 255; cap += 5) {
            int mx = vs_max(g, cap), lo = vs_floor(g, cap);
            CHECK((mx >= 1 || cap == 255) && mx <= 100, "max %d", mx);
            for (int p = 0; p <= mx; p++) {
                int a = vs_att_cap(g, p, cap);
                CHECK(a >= cap || p == 0, "plafond %d depasse : %d", cap, a);
                CHECK(vs_pct(g, a, cap) == p, "aller-retour gain %d plafond %d : %d -> %d -> %d", g, cap, p, a, vs_pct(g, a, cap));
            }
            /* whatever the saved value: the steps never get stuck and stay within the bounds */
            for (int a = 0; a <= 255; a++) {
                int up = vs_step(g, a, cap, 1), dn = vs_step(g, a, cap, -1), p = vs_pct(g, a, cap);
                CHECK(up >= lo && dn <= 255 && up <= dn, "cran gain %d plafond %d att %d", g, cap, a);
                CHECK(p == mx || vs_pct(g, up, cap) == p + 1, "cran + bloque");
                CHECK(p == 0 || vs_pct(g, dn, cap) == p - 1, "cran - bloque");
            }
        }
    }
}

/* ----------------------------------------------------------------- MP3 */
static unsigned rs = 1;
static unsigned rnd(void) { rs = rs * 1103515245u + 12345u; return rs >> 16 & 0x7fff; }
typedef struct { unsigned char *b; size_t n, cap; } out_t;
static void put(out_t *o, const void *p, size_t n)
{
    if (o->n + n > o->cap) { o->cap = (o->n + n) * 2; o->b = realloc(o->b, o->cap); }
    memcpy(o->b + o->n, p, n); o->n += n;
}
static void bits(unsigned char *b, int *at, int n, unsigned v)
{
    for (int i = n - 1; i >= 0; i--, ++*at) if (v >> i & 1) b[*at >> 3] |= (unsigned char)(0x80 >> (*at & 7));
}
/* one 44.1 kHz frame; mpeg1 stereo or mpeg2 (22.05 kHz) mono */
static void frame(out_t *o, int m1, int br, int pad, int *resv)
{
    static const int B1[] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320}, B2[] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    unsigned char f[1500] = {0xFF, m1 ? 0xFB : 0xF3, (unsigned char)(br << 4 | pad << 1), m1 ? 0x00 : 0xC0};
    int len = (m1 ? 144000 * B1[br] / 44100 : 72000 * B2[br] / 22050) + pad, si = m1 ? 32 : 9, nch = m1 ? 2 : 1, ngr = m1 ? 2 : 1;
    int body = len - 4 - si, at = 32, back = *resv > (m1 ? 511 : 255) ? (m1 ? 511 : 255) : *resv;
    int avail = (body + back) * 8 * 3 / 4 / (nch * ngr);
    for (int i = 4 + si; i < len; i++) f[i] = (unsigned char)rnd();
    bits(f, &at, m1 ? 9 : 8, (unsigned)back);
    bits(f, &at, m1 ? 3 : 1, 0);
    if (m1) bits(f, &at, 8, 0);
    int used = 0;
    for (int g = 0; g < ngr * nch; g++) {
        int pl = avail > 4095 ? 4095 : avail;
        used += pl;
        bits(f, &at, 12, (unsigned)pl); bits(f, &at, 9, 12 + rnd() % 30); bits(f, &at, 8, 150 + rnd() % 20);
        bits(f, &at, m1 ? 4 : 9, 0); bits(f, &at, 1, 0);
        bits(f, &at, 5, 1 + rnd() % 3); bits(f, &at, 5, 5 + rnd() % 3); bits(f, &at, 5, 7 + rnd() % 3);
        bits(f, &at, 4, 4); bits(f, &at, 3, 3);
        bits(f, &at, m1 ? 3 : 2, 0);
    }
    *resv = back + body - (used + 7) / 8;
    if (*resv < 0) *resv = 0;
    put(o, f, (size_t)len);
}
static void save(const char *p, const out_t *o) { FILE *f = fopen(p, "wb"); fwrite(o->b, 1, o->n, f); fclose(f); }

static void t_mp3(const char *name, int m1, int vbr, int id3, int junk, int hole, int irregular)
{
    const char *path = "build/host/t.mp3";
    out_t o = {0};
    int resv = 0, nf = 1200;
    if (id3) { unsigned char h[10] = {'I', 'D', '3', 3, 0, 0, 0, 0, 0x10, 0}; put(&o, h, 10); unsigned char z[2048] = {0}; put(&o, z, 2048); }
    if (junk) { unsigned char z[700]; for (int i = 0; i < 700; i++) z[i] = (unsigned char)(rnd() & 0x7f); put(&o, z, 700); }
    for (int i = 0; i < nf; i++) {
        if (hole && i == 600) { unsigned char z[300]; for (int k = 0; k < 300; k++) z[k] = (unsigned char)(rnd() & 0x7f); put(&o, z, 300); }
        frame(&o, m1, vbr ? 5 + (int)(rnd() % 9) : 9, (int)(rnd() & 1), &resv);
    }
    save(path, &o);
    drmp3 m;
    if (!drmp3_init_file(&m, path, NULL)) { CHECK(0, "%s : ouverture", name); free(o.b); return; }
    size_t ch = m.channels, tot = (size_t)nf * (m1 ? 1152 : 576) + 4608;
    short *ref = calloc(tot * ch, 2);
    size_t n = (size_t)drmp3_read_pcm_frames_s16(&m, tot, ref);
    long energy = 0;
    for (size_t i = 0; i < n * ch; i++) energy += ref[i] != 0;
    CHECK(energy > (long)(n * ch / 2), "%s : flux d'essai presque muet (%ld/%zu)", name, energy, n * ch);
    int guided = 0, exact = 0, tries = 60;
    mp3idx_drop();
    for (int t = 0; t < tries; t++) {
        uint64_t fr = t == 0 ? 0 : t == 1 ? 1 : t == 2 ? 1152 * 16 : (uint64_t)((double)rnd() / 0x7fff * (double)(n - 5000));
        uint64_t byte, first, fn; unsigned spf; drmp3_seek_point sp;
        short got[4096 * 2];
        int ok = !mp3idx_find(path, m.streamStartOffset, fr + m.delayInPCMFrames, &byte, &first, &fn, &spf);
        if (!ok) continue;
        guided++;
        sp.seekPosInBytes = byte; sp.pcmFrameIndex = fn * spf; sp.mp3FramesToDiscard = (drmp3_uint16)(fn - first); sp.pcmFramesToDiscard = 0;
        drmp3_bind_seek_table(&m, 1, &sp);
        drmp3_bool32 r = drmp3_seek_to_pcm_frame(&m, fr);
        drmp3_bind_seek_table(&m, 0, NULL);
        size_t g = (size_t)drmp3_read_pcm_frames_s16(&m, 4096, got);
        int same = r && g == 4096 && !memcmp(got, ref + fr * ch, g * ch * 2);
        exact += same;
        if (!same && !irregular) CHECK(0, "%s : saut a %llu different (r=%d lu=%zu)", name, (unsigned long long)fr, (int)r, g);
    }
    printf("  %-28s %d sauts guides sur %d, %d exacts\n", name, guided, tries, exact);
    if (!irregular) CHECK(guided == tries, "%s : %d sauts sans index", name, tries - guided);
    else CHECK(guided < tries && exact == guided, "%s : un flux irregulier doit repasser par la methode d'origine", name);
    /* end of file and missing file */
    uint64_t a, b, c; unsigned s;
    CHECK(mp3idx_find(path, m.streamStartOffset, (uint64_t)nf * 1152 * 10, &a, &b, &c, &s) < 0, "%s : au-dela de la fin", name);
    CHECK(mp3idx_find("build/host/absent.mp3", 0, 0, &a, &b, &c, &s) < 0, "fichier absent");
    drmp3_uninit(&m);
    free(ref); free(o.b);
}
int main(void)
{
    t_volume();
    t_mp3("mpeg1 cbr", 1, 0, 0, 0, 0, 0);
    t_mp3("mpeg1 vbr + id3", 1, 1, 1, 0, 0, 0);
    t_mp3("mpeg2 mono vbr", 0, 1, 1, 0, 0, 0);
    t_mp3("octets parasites au debut", 1, 1, 1, 1, 0, 0);
    t_mp3("trou au milieu", 1, 1, 0, 0, 1, 1);
    mp3idx_drop();
    printf("test_player : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
