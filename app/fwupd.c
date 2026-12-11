/* fwupd.c : lit l'image ISO 9660 d'un r3.upt et controle ses empreintes. Lecture seule. */
#include <ctype.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include "fwupd.h"

/* ------------------------------------------------------------------ MD5 (RFC 1321) */
typedef struct { uint32_t h[4]; uint64_t len; uint8_t buf[64]; } md5_t;
static void md5_block(md5_t *m, const uint8_t *p)
{
    static const uint32_t K[64] = {
        0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
        0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
        0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
        0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
        0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
        0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
        0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
        0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
    static const uint8_t R[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
    uint32_t w[16], a = m->h[0], b = m->h[1], c = m->h[2], d = m->h[3];
    memcpy(w, p, 64);                                   /* processeur petit-boutiste */
    for (int i = 0; i < 64; i++) {
        uint32_t f;
        int g;
        if (i < 16) { f = (b & c) | (~b & d); g = i; }
        else if (i < 32) { f = (d & b) | (~d & c); g = (5 * i + 1) & 15; }
        else if (i < 48) { f = b ^ c ^ d; g = (3 * i + 5) & 15; }
        else { f = c ^ (b | ~d); g = (7 * i) & 15; }
        uint32_t x = a + f + K[i] + w[g];
        int s = R[(i / 16) * 4 + (i & 3)];
        a = d; d = c; c = b;
        b += (x << s) | (x >> (32 - s));
    }
    m->h[0] += a; m->h[1] += b; m->h[2] += c; m->h[3] += d;
}
static void md5_init(md5_t *m) { m->h[0] = 0x67452301; m->h[1] = 0xefcdab89; m->h[2] = 0x98badcfe; m->h[3] = 0x10325476; m->len = 0; }
static void md5_add(md5_t *m, const uint8_t *p, size_t n)
{
    size_t fill = (size_t)(m->len & 63);
    m->len += n;
    if (fill) {
        size_t k = 64 - fill < n ? 64 - fill : n;
        memcpy(m->buf + fill, p, k);
        p += k; n -= k;
        if (fill + k < 64) return;
        md5_block(m, m->buf);
    }
    while (n >= 64) { md5_block(m, p); p += 64; n -= 64; }
    memcpy(m->buf, p, n);
}
static void md5_hex(md5_t *m, char out[33])
{
    uint64_t bits = m->len * 8;
    uint8_t pad[72] = {0x80};
    size_t fill = (size_t)(m->len & 63), n = (fill < 56 ? 56 : 120) - fill;
    md5_add(m, pad, n);
    md5_add(m, (const uint8_t *)&bits, 8);
    for (int i = 0; i < 16; i++) sprintf(out + 2 * i, "%02x", (m->h[i / 4] >> (8 * (i & 3))) & 255);
}
void md5_string(const char *s, char out[33])
{
    md5_t m;
    md5_init(&m);
    md5_add(&m, (const uint8_t *)s, strlen(s));
    md5_hex(&m, out);
}

/* ------------------------------------------------------------------ ISO 9660 : fichiers de la racine */
typedef struct { char name[32]; uint64_t off; uint32_t size; } ent_t;
static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static int iso_list(int fd, uint64_t total, ent_t *e, int max)
{
    uint8_t s[2048], dir[8192];
    if (pread(fd, s, sizeof s, 16 * 2048) != sizeof s || s[0] != 1 || memcmp(s + 1, "CD001", 5)) return -1;
    uint32_t lba = le32(s + 156 + 2), len = le32(s + 156 + 10);
    if (!len || len > sizeof dir || pread(fd, dir, len, (off_t)lba * 2048) != (ssize_t)len) return -1;
    int n = 0;
    for (uint32_t i = 0; i + 34 <= len;) {
        uint32_t rl = dir[i];
        if (!rl) { i = (i / 2048 + 1) * 2048; continue; }
        uint32_t nl = dir[i + 32];
        if (rl < 33 + nl || i + rl > len) return -1;
        if (!(dir[i + 25] & 2) && nl && nl < sizeof e->name && n < max) {
            ent_t *f = &e[n++];
            memcpy(f->name, dir + i + 33, nl);
            f->name[nl] = 0;
            f->name[strcspn(f->name, ";")] = 0;
            f->off = (uint64_t)le32(dir + i + 2) * 2048;
            f->size = le32(dir + i + 10);
            if (f->off + f->size > total) return -1;        /* copie tronquee */
        }
        i += rl;
    }
    return n;
}
static const ent_t *find(const ent_t *e, int n, const char *name)
{
    for (int i = 0; i < n; i++) if (!strcasecmp(e[i].name, name)) return &e[i];
    return NULL;
}
static int read_text(int fd, const ent_t *f, char *out, size_t cap)
{
    if (!f || !f->size || f->size >= cap || pread(fd, out, f->size, (off_t)f->off) != (ssize_t)f->size) return -1;
    out[f->size] = 0;
    return 0;
}
/* valeur de "cle=" dans [p, end) ; les espaces de debut de ligne sont ignores */
static int value(const char *p, const char *end, const char *key, char *out, size_t cap)
{
    size_t k = strlen(key);
    for (const char *l = p; l < end;) {
        while (l < end && (*l == ' ' || *l == '\t')) l++;
        const char *nl = memchr(l, '\n', (size_t)(end - l));
        const char *stop = nl ? nl : end;
        if ((size_t)(stop - l) > k && !memcmp(l, key, k) && l[k] == '=') {
            size_t n = (size_t)(stop - l) - k - 1;
            while (n && isspace((unsigned char)l[k + n])) n--;
            if (n >= cap) return -1;
            memcpy(out, l + k + 1, n);
            out[n] = 0;
            return 0;
        }
        l = stop + 1;
    }
    return -1;
}

static int check_sum(int fd, const ent_t *f, const char *want)
{
    uint8_t *buf = malloc(32768);
    if (!buf) return FW_BAD;
    md5_t m;
    md5_init(&m);
    uint64_t off = f->off, left = f->size;
    while (left) {
        ssize_t r = pread(fd, buf, left < 32768 ? (size_t)left : 32768, (off_t)off);
        if (r <= 0) { free(buf); return FW_BAD; }
        md5_add(&m, buf, (size_t)r);
        off += (uint64_t)r; left -= (uint64_t)r;
    }
    free(buf);
    char got[33];
    md5_hex(&m, got);
    return strcasecmp(got, want) ? FW_SUM : FW_OK;
}

static int verify_fd(int fd, char *ver, size_t cap)
{
    struct stat st;
    if (fstat(fd, &st)) return FW_BAD;
    ent_t e[16];
    int n = iso_list(fd, (uint64_t)st.st_size, e, 16);
    if (n <= 0) return FW_BAD;
    char t[4096], name[32];
    if (read_text(fd, find(e, n, "VERSION.TXT"), t, sizeof t)) return FW_BAD;
    if (value(t, t + strlen(t), "name", name, sizeof name) || strcmp(name, "r3")) return FW_MODEL;
    if (value(t, t + strlen(t), "ver", ver, cap)) snprintf(ver, cap, "?");
    if (read_text(fd, find(e, n, "UPDATE.TXT"), t, sizeof t)) return FW_BAD;
    int rootfs = 0, parts = 0;
    for (char *p = t; (p = strstr(p, "={")) != NULL;) {          /* un bloc par partie a ecrire */
        char *end = strchr(p, '}');
        if (!end) return FW_BAD;
        char path[64], md5[40], part[32];
        if (value(p + 2, end, "name", part, sizeof part) || value(p + 2, end, "file_path", path, sizeof path) ||
            value(p + 2, end, "md5", md5, sizeof md5)) return FW_BAD;
        const char *base = strrchr(path, '/');
        const ent_t *f = find(e, n, base ? base + 1 : path);
        if (!f) return FW_BAD;
        int r = check_sum(fd, f, md5);
        if (r) return r;
        if (!strcmp(part, "rootfs")) rootfs = 1;
        parts++;
        p = end;
    }
    return parts && rootfs ? FW_OK : FW_BAD;
}
int fw_verify(const char *path, char *ver, size_t cap)
{
    if (cap) ver[0] = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return FW_NOFILE;
    int r = verify_fd(fd, ver, cap);
    close(fd);
    return r;
}

/* ------------------------------------------------------------------ dans un fil (≈ 50 Mo a lire) */
static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static int running, finished, result;
static char g_path[128], g_ver[40];

static void *job(void *arg)
{
    (void)arg;
    char v[40];
    int r = fw_verify(g_path, v, sizeof v);
    pthread_mutex_lock(&mx);
    result = r;
    snprintf(g_ver, sizeof g_ver, "%s", v);
    finished = 1;
    pthread_mutex_unlock(&mx);
    return NULL;
}
int fw_start(const char *path)
{
    pthread_mutex_lock(&mx);
    int busy = running;
    if (!busy) { running = 1; finished = 0; snprintf(g_path, sizeof g_path, "%s", path); }
    pthread_mutex_unlock(&mx);
    if (busy) return -1;
    pthread_t th;
    if (pthread_create(&th, NULL, job, NULL)) { running = 0; return -1; }
    pthread_detach(th);
    return 0;
}
int fw_done(int *res, char *ver, size_t cap)
{
    pthread_mutex_lock(&mx);
    int d = running && finished;
    if (d) { running = 0; *res = result; snprintf(ver, cap, "%s", g_ver); }
    pthread_mutex_unlock(&mx);
    return d;
}
