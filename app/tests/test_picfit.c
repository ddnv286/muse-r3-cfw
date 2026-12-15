/* test_picfit.c : mise a l'ecran des images de l'economiseur (make test-host) */
#include "../picfit.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("ECHEC %s:%d : ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define W 360
#define H 480
static uint16_t *out;
static int R(int x, int y) { return out[y * W + x] >> 11; }
static int G(int x, int y) { return out[y * W + x] >> 5 & 63; }
static int B(int x, int y) { return out[y * W + x] & 31; }
/* image : fond (r,g,b), moitie gauche rouge, moitie droite verte a l'interieur d'une marge m */
static uint8_t *mk(int w, int h, int m, int bg)
{
    uint8_t *p = malloc((size_t)w * h * 3);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint8_t *q = p + ((size_t)y * w + x) * 3;
        if (x < m || y < m || x >= w - m || y >= h - m) q[0] = q[1] = q[2] = bg;
        else { q[0] = x < w / 2 ? 255 : 0; q[1] = x < w / 2 ? 0 : 255; q[2] = 0; }
    }
    return p;
}
int main(void)
{
    /* tampon alloue a la taille exacte : AddressSanitizer voit tout debordement */
    out = malloc(W * H * 2);
    static const int sz[][2] = {{1, 1}, {2, 1}, {1, 2}, {3, 5000}, {5000, 3}, {359, 479}, {360, 480}, {361, 481}, {1080, 2400}, {2400, 1080}, {1536, 1024}, {600, 600}, {120, 90}, {719, 961}, {17, 4001}};
    for (unsigned i = 0; i < sizeof sz / sizeof *sz; i++) {
        int w = sz[i][0], h = sz[i][1];
        uint8_t *p = malloc((size_t)w * h * 3);
        memset(p, 200, (size_t)w * h * 3);
        pic_fit(p, w, h, out, W, H);
        int bad = 0;                                          /* image unie : ecran uni, bandes comprises */
        for (int k = 0; k < W * H; k++) bad += (out[k] >> 11) < 25 || (out[k] >> 11) > 26 || (out[k] >> 5 & 63) < 50 || (out[k] >> 5 & 63) > 51;
        CHECK(!bad, "%dx%d : %d pixels d'une autre couleur", w, h, bad);
        free(p);
    }
    uint8_t *p = mk(1080, 1920, 0, 0);                        /* fond d'ecran de telephone : remplit */
    pic_fit(p, 1080, 1920, out, W, H);
    CHECK(R(2, 2) == 31 && G(2, 2) == 0 && G(W - 3, H - 3) == 63 && R(W - 3, H - 3) == 0, "9:16 doit remplir l'ecran");
    CHECK(R(W / 2 - 4, H / 2) == 31 && G(W / 2 + 4, H / 2) == 63, "9:16 doit rester centre");
    free(p);
    p = mk(1080, 2400, 0, 0);                                 /* telephone recent, 9:20 : remplit aussi */
    pic_fit(p, 1080, 2400, out, W, H);
    CHECK(R(2, 2) == 31 && G(W - 3, H - 3) == 63, "9:20 doit remplir l'ecran");
    free(p);
    p = mk(300, 2000, 20, 0);                                 /* bande tres haute : entiere */
    pic_fit(p, 300, 2000, out, W, H);
    CHECK(R(W / 2 - 20, 9) == 31 && G(W / 2 + 20, H - 10) == 63 && R(W / 2 - 20, 1) == 0 && R(20, H / 2) == 0, "bande haute : entiere, marges comprises");
    free(p);
    p = mk(1000, 1000, 0, 0);                                 /* carre : remplit (un quart perdu) */
    pic_fit(p, 1000, 1000, out, W, H);
    CHECK(R(2, 2) == 31 && G(W - 3, 2) == 63, "un carre doit remplir l'ecran");
    free(p);
    p = mk(1536, 1024, 40, 7);                                /* paysage : entier, bandes de la couleur du bord */
    pic_fit(p, 1536, 1024, out, W, H);
    CHECK(R(W / 2, 4) <= 1 && G(W / 2, 4) <= 2 && B(W / 2, 4) <= 1, "bande du haut : %d %d %d", R(W / 2, 4), G(W / 2, 4), B(W / 2, 4));
    CHECK(R(20, H / 2) == 31 && G(W - 20, H / 2) == 63, "paysage : les deux cotes doivent etre visibles");
    CHECK(R(20, H / 2 - 130) <= 1 && R(20, H / 2 + 130) <= 1, "paysage : hauteur");
    free(p);
    p = mk(1536, 1024, 0, 0);                                 /* bord non uni : bandes noires */
    pic_fit(p, 1536, 1024, out, W, H);
    CHECK(R(10, 4) <= 0 && G(W - 10, 4) <= 0, "bande d'un bord varie : noire");
    free(p);
    p = mk(120, 160, 0, 0);                                   /* petite image : agrandie, sans trou */
    pic_fit(p, 120, 160, out, W, H);
    CHECK(R(0, 0) == 31 && G(W - 1, H - 1) == 63, "petite image agrandie");
    int steps = 0;
    for (int x = 1; x < W; x++) steps += R(x, 100) > R(x - 1, 100) + 1;
    CHECK(!steps, "agrandissement : %d remontees", steps);
    free(p);

    uint16_t *s = malloc(248 * 248 * 2), *d = malloc(360 * 360 * 2);
    for (int i = 0; i < 248 * 248; i++) s[i] = i % 248 < 124 ? 0xF800 : 0xFFFF;
    pic_up565(s, 248, d, 360);
    CHECK(d[0] >> 11 == 31 && (d[0] & 2047) == 0 && d[359] == 0xFFFF && d[360 * 360 - 1] == 0xFFFF, "pochette agrandie : %04x %04x", d[0], d[359]);
    for (int i = 0; i < 248 * 248; i++) s[i] = 0;
    pic_up565(s, 248, d, 360);
    int nz = 0;
    for (int i = 0; i < 360 * 360; i++) nz += d[i] >> 11 > 0;
    CHECK(!nz, "noir : %d pixels clairs", nz);
    free(s); free(d); free(out);
    printf("test_picfit : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
