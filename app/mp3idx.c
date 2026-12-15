/* mp3idx.c : voir mp3idx.h */
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#include "mp3idx.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define STEP 32                      /* un repere toutes les 32 trames : 0,8 s environ, 4 octets chacun */
#define BUFSZ 32768
#define SYNC_MAX 65536

static struct {
    char path[512];
    uint64_t size, start, base, next;      /* base : premiere trame ; next : octet de la trame n, pas encore lue */
    int64_t mtime;
    uint32_t n, cap, key;            /* n : trames parcourues ; key : version, couche et frequence de la premiere */
    uint32_t *pt;                    /* octet de la trame k * STEP, relatif a base */
} X;
static uint8_t buf[BUFSZ];
static uint64_t buf_at;
static int buf_n;

void mp3idx_drop(void) { free(X.pt); memset(&X, 0, sizeof X); }

static const uint8_t *at(int fd, uint64_t p)
{
    if (p < buf_at || p + 4 > buf_at + (uint64_t)buf_n) {
        ssize_t r = pread(fd, buf, sizeof buf, (off_t)p);
        buf_at = p; buf_n = r > 0 ? (int)r : 0;
        if (buf_n < 4) return NULL;
    }
    return buf + (p - buf_at);
}
/* octets de la trame (couche III seule), 0 si l'en-tete n'est pas valable */
static unsigned hdr(const uint8_t *h, uint32_t *key, unsigned *spf)
{
    static const uint16_t BR1[15] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320};
    static const uint16_t BR2[15] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160};
    static const uint16_t SR[3] = {44100, 48000, 32000};
    if (h[0] != 0xFF || (h[1] & 0xE0) != 0xE0) return 0;
    int ver = h[1] >> 3 & 3, lay = h[1] >> 1 & 3, br = h[2] >> 4, sr = h[2] >> 2 & 3;
    if (ver == 1 || lay != 1 || br == 0 || br == 15 || sr == 3) return 0;
    unsigned rate = SR[sr] >> (ver == 3 ? 0 : ver == 2 ? 1 : 2);
    *key = (uint32_t)(ver << 4 | sr);
    *spf = ver == 3 ? 1152 : 576;
    return (ver == 3 ? 144000u * BR1[br] : 72000u * BR2[br]) / rate + (h[2] >> 1 & 1);
}
static int walk(int fd, uint64_t *pos, uint32_t *key, unsigned *spf)
{
    uint32_t k;
    const uint8_t *h = at(fd, *pos);
    unsigned len = h ? hdr(h, &k, spf) : 0;
    if (!len || (*key && k + 1 != *key) || *pos + len > X.size) return -1;
    *key = k + 1;
    *pos += len;
    return 0;
}
/* premiere trame : comme minimp3, un en-tete suivi de 10 autres coherents ; les octets parasites (etiquette mal remplie) sont sautes */
static int sync_first(int fd, uint64_t *pos)
{
    for (uint64_t p = *pos, end = p + SYNC_MAX; p < end; p++) {
        const uint8_t *h = at(fd, p);
        if (!h) return -1;
        if (h[0] != 0xFF) continue;
        uint64_t q = p;
        uint32_t k = 0;
        unsigned spf;
        int n = 0;
        while (n < 11 && !walk(fd, &q, &k, &spf)) n++;
        if (n == 11 || (n && q == X.size)) { *pos = p; return 0; }
    }
    return -1;
}
int mp3idx_find(const char *path, uint64_t start, uint64_t pcm, uint64_t *byte, uint64_t *first, uint64_t *frame, unsigned *spf)
{
    struct stat st;
    int fd = open(path, O_RDONLY | O_CLOEXEC), rc = -1;
    if (fd < 0) return -1;
    buf_n = 0;
    if (fstat(fd, &st) || strlen(path) >= sizeof X.path) goto out;
    if (strcmp(path, X.path) || X.size != (uint64_t)st.st_size || X.mtime != (int64_t)st.st_mtime || X.start != start) {
        mp3idx_drop();
        snprintf(X.path, sizeof X.path, "%s", path);
        X.size = (uint64_t)st.st_size; X.mtime = (int64_t)st.st_mtime; X.start = X.next = start;
        if (sync_first(fd, &X.next)) X.next = X.size;            /* rien de lisible : les essais suivants echouent tout de suite */
        X.base = X.next;
    }
    const uint8_t *h = at(fd, X.base);
    uint32_t k;
    if (!h || !hdr(h, &k, spf)) goto out;
    uint64_t want = pcm / *spf;
    if (want > 0x7fffffff) goto out;
    while (X.n <= want) {
        if (X.n % STEP == 0) {
            uint32_t i = X.n / STEP;
            if (X.next - X.base > 0xffffffffu) goto out;
            if (i >= X.cap) {
                uint32_t c = X.cap ? X.cap * 2 : 512;
                uint32_t *p = realloc(X.pt, c * sizeof *p);
                if (!p) goto out;
                X.pt = p; X.cap = c;
            }
            X.pt[i] = (uint32_t)(X.next - X.base);
        }
        if (walk(fd, &X.next, &X.key, spf)) goto out;
        X.n++;
    }
    uint64_t f = want > MP3IDX_LEAD ? want - MP3IDX_LEAD : 0, p = X.base + X.pt[f / STEP];
    for (uint64_t i = f / STEP * STEP; i < f; i++) if (walk(fd, &p, &X.key, spf)) goto out;
    *byte = p; *first = f; *frame = want;
    rc = 0;
out:
    close(fd);
    return rc;
}
