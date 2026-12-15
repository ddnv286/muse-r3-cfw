/* test_png.c : decodage PNG reduit ligne par ligne, compare a stb_image (make test-host) */
#include "../pngrow.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "../../third_party/stb/stb_image.h"
#include "png_samples.h"
int main(void)
{
    int checks = 0, fails = 0;
    for (unsigned i = 0; i < sizeof samples / sizeof *samples; i++) {
        const uint8_t *b = samples[i].p;
        size_t len = samples[i].n;
        for (int ms = 0; ms <= 24; ms += 12) {
            int w = 0, h = 0, W, H, q, worst = 0;
            uint8_t *a = png_decode_scaled(b, len, ms, 1 << 20, &w, &h), *s = stbi_load_from_memory(b, (int)len, &W, &H, &q, 4);
            int k = s && ms ? (W < H ? W : H) / ms : 1;
            if (k < 1) k = 1;
            checks++;
            if (!a || !s || w != W / k || h != H / k) { fails++; printf("ECHEC echantillon %u, cote %d : pas lu ou mauvaise taille\n", i, ms); free(a); free(s); continue; }
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) for (int j = 0; j < 3; j++) {
                int t = 0;
                for (int v = 0; v < k; v++) for (int u = 0; u < k; u++) { uint8_t *p = s + ((size_t)(y * k + v) * W + x * k + u) * 4; t += (p[j] * p[3] + 127) / 255; }
                int d = abs((t + k * k / 2) / (k * k) - a[(y * w + x) * 3 + j]);
                if (d > worst) worst = d;
            }
            if (worst) { fails++; printf("ECHEC echantillon %u, reduction %d : ecart %d\n", i, k, worst); }
            free(a);
            free(s);
        }
        for (int r = 0; r < 300; r++) {                 /* fichiers abimes ou coupes : AddressSanitizer surveille */
            size_t n = r % 4 ? len : (size_t)rand() % len + 1;
            uint8_t *m = malloc(n);
            int w, h;
            memcpy(m, b, n);
            for (int u = 0; u <= r % 5; u++) m[rand() % n] = rand();
            free(png_decode_scaled(m, n, 24, 1 << 20, &w, &h));
            free(m);
        }
    }
    int w, h;
    checks++;
    if (png_decode_scaled(samples[0].p, samples[0].n, 0, 8, &w, &h)) { fails++; printf("ECHEC : limite de memoire ignoree\n"); }
    printf("test_png : %d controles, %d echec(s)\n", checks, fails);
    return fails != 0;
}
