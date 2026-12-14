/* tagutil.c : petits utilitaires partages par lib.c et lyrics.c pour lire les etiquettes (ID3v2, FLAC, RIFF). */
#include "tagutil.h"
#include <string.h>
#include <unistd.h>

uint32_t tu_be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
uint32_t tu_le32(const uint8_t *p) { return ((uint32_t)p[3] << 24) | (p[2] << 16) | (p[1] << 8) | p[0]; }
uint32_t tu_synchsafe(const uint8_t *p) { return ((uint32_t)(p[0] & 0x7f) << 21) | ((p[1] & 0x7f) << 14) | ((p[2] & 0x7f) << 7) | (p[3] & 0x7f); }
int tu_pread_all(int fd, void *b, size_t n, off_t off)
{
    ssize_t r = pread(fd, b, n, off);
    return r == (ssize_t)n ? 0 : -1;
}

void tu_put_utf8(char *d, size_t n, size_t *o, unsigned c)
{
    char tmp[4];
    int k;
    if (c < 0x80) { tmp[0] = c; k = 1; }
    else if (c < 0x800) { tmp[0] = 0xC0 | (c >> 6); tmp[1] = 0x80 | (c & 0x3F); k = 2; }
    else if (c < 0x10000) { tmp[0] = 0xE0 | (c >> 12); tmp[1] = 0x80 | ((c >> 6) & 0x3F); tmp[2] = 0x80 | (c & 0x3F); k = 3; }
    else { tmp[0] = 0xF0 | (c >> 18); tmp[1] = 0x80 | ((c >> 12) & 0x3F); tmp[2] = 0x80 | ((c >> 6) & 0x3F); tmp[3] = 0x80 | (c & 0x3F); k = 4; }
    if (*o + k >= n) return;
    memcpy(d + *o, tmp, k);
    *o += k;
}
/* decode un champ texte ID3 (octet d'encodage + donnees) en UTF-8 */
void tu_id3_text(const uint8_t *b, size_t n, char *dst, size_t dn)
{
    size_t o = 0;
    dst[0] = 0;
    if (n < 1) return;
    int enc = b[0];
    b++; n--;
    if (enc == 0) { for (size_t i = 0; i < n && b[i]; i++) tu_put_utf8(dst, dn, &o, b[i]); }
    else if (enc == 3) { for (size_t i = 0; i < n && b[i]; i++) if (o + 1 < dn) dst[o++] = b[i]; }
    else {
        int le = enc == 1 ? 1 : 0;
        size_t i = 0;
        if (enc == 1 && n >= 2) { if (b[0] == 0xFF && b[1] == 0xFE) { le = 1; i = 2; } else if (b[0] == 0xFE && b[1] == 0xFF) { le = 0; i = 2; } }
        for (; i + 1 < n; i += 2) {
            unsigned u = le ? (b[i] | (b[i + 1] << 8)) : ((b[i] << 8) | b[i + 1]);
            if (!u) break;
            if (u >= 0xD800 && u < 0xDC00 && i + 3 < n) {
                unsigned u2 = le ? (b[i + 2] | (b[i + 3] << 8)) : ((b[i + 2] << 8) | b[i + 3]);
                u = 0x10000 + ((u - 0xD800) << 10) + (u2 - 0xDC00);
                i += 2;
            }
            tu_put_utf8(dst, dn, &o, u);
        }
    }
    dst[o] = 0;
}
