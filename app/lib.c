/* lib.c : bibliotheque musicale : tags (Vorbis/ID3v2/RIFF INFO), index sur /data, scan incremental, vues. */
#define _GNU_SOURCE
#include "app.h"
#include "jmdl.h"
#include "ffdec.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/resource.h>
#include <sys/syscall.h>

/* ------------------------------------------------------------------ chaines */
static int fold_cp(unsigned c)
{
    static const char t1[] = "aaaaaaaceeeeiiiidnooooo*ouuuuyts"; /* U+00C0..U+00DF */
    static const char t2[] = "aaaaaaaceeeeiiiidnooooo/ouuuuyty"; /* U+00E0..U+00FF */
    if (c < 0x80) return (c >= 'A' && c <= 'Z') ? (int)(c + 32) : (int)c;
    if (c >= 0xC0 && c <= 0xDF) return t1[c - 0xC0];
    if (c >= 0xE0 && c <= 0xFF) return t2[c - 0xE0];
    if (c == 0x152 || c == 0x153) return 'o';
    return (int)c;
}
static unsigned next_cp(const unsigned char **pp)
{
    const unsigned char *p = *pp;
    unsigned c = *p++;
    if (c >= 0xC2 && c < 0xE0 && (p[0] & 0xC0) == 0x80) { c = ((c & 0x1F) << 6) | (p[0] & 0x3F); p++; }
    else if (c >= 0xE0 && c < 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80) { c = ((c & 0x0F) << 12) | ((p[0] & 0x3F) << 6) | (p[1] & 0x3F); p += 2; }
    else if (c >= 0xF0 && (p[0] & 0xC0) == 0x80 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { c = ((c & 7) << 18) | ((p[0] & 0x3F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F); p += 3; }
    *pp = p;
    return c;
}
int fold_cmp(const char *a, const char *b)
{
    const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
    for (;;) {
        if (!*x || !*y) return (int)*x - (int)*y;
        int fx = fold_cp(next_cp(&x)), fy = fold_cp(next_cp(&y));
        if (fx != fy) return fx - fy;
    }
}
const char *lib_basename(const char *p)
{
    const char *s = strrchr(p, '/');
    return s ? s + 1 : p;
}

typedef struct { char *p; size_t n, cap; } pb_t;
static void pb_init(pb_t *b) { b->cap = 1 << 16; b->p = malloc(b->cap); b->p[0] = 0; b->n = 1; }
static uint32_t pb_add(pb_t *b, const char *s)
{
    if (!s || !*s) return 0;
    size_t l = strlen(s) + 1;
    if (b->n + l > b->cap) { while (b->n + l > b->cap) b->cap *= 2; b->p = realloc(b->p, b->cap); }
    memcpy(b->p + b->n, s, l);
    uint32_t o = (uint32_t)b->n;
    b->n += l;
    return o;
}

/* ------------------------------------------------------------------- tags */
typedef struct {
    char title[192], artist[128], album[160], aartist[128], genre[64];
    int trackno, disc, year;
    uint32_t dur_ms, rate;
    int bits, ch;
} tags_t;

static void setf(char *dst, size_t n, const char *s, size_t len)
{
    while (len && (unsigned char)*s <= ' ') { s++; len--; }
    while (len && ((unsigned char)s[len - 1] <= ' ')) len--;
    size_t orig = len;
    if (len >= n) len = n - 1;
    /* ne pas couper au milieu d'un caractere UTF-8 */
    while (len && len < orig && ((unsigned char)s[len] & 0xC0) == 0x80) len--;
    memcpy(dst, s, len);
    dst[len] = 0;
}
static uint32_t be32(const uint8_t *p) { return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3]; }
static uint32_t le32(const uint8_t *p) { return ((uint32_t)p[3] << 24) | (p[2] << 16) | (p[1] << 8) | p[0]; }
static uint32_t synchsafe(const uint8_t *p) { return ((uint32_t)(p[0] & 0x7f) << 21) | ((p[1] & 0x7f) << 14) | ((p[2] & 0x7f) << 7) | (p[3] & 0x7f); }

static int pread_all(int fd, void *b, size_t n, off_t off)
{
    ssize_t r = pread(fd, b, n, off);
    return r == (ssize_t)n ? 0 : -1;
}

static int year_of(const char *s)      /* 4 chiffres en tete (« 1998 », « 1998-05-01 ») */
{
    while (*s == ' ') s++;
    if (s[0] >= '0' && s[0] <= '9' && s[1] >= '0' && s[1] <= '9' && s[2] >= '0' && s[2] <= '9' && s[3] >= '0' && s[3] <= '9')
        return (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    return 0;
}
static const char *const ID3G[80] = {"Blues", "Classic Rock", "Country", "Dance", "Disco", "Funk", "Grunge", "Hip-Hop", "Jazz", "Metal",
  "New Age", "Oldies", "Other", "Pop", "R&B", "Rap", "Reggae", "Rock", "Techno", "Industrial", "Alternative", "Ska", "Death Metal",
  "Pranks", "Soundtrack", "Euro-Techno", "Ambient", "Trip-Hop", "Vocal", "Jazz+Funk", "Fusion", "Trance", "Classical", "Instrumental",
  "Acid", "House", "Game", "Sound Clip", "Gospel", "Noise", "Alt. Rock", "Bass", "Soul", "Punk", "Space", "Meditative",
  "Instrumental Pop", "Instrumental Rock", "Ethnic", "Gothic", "Darkwave", "Techno-Industrial", "Electronic", "Pop-Folk", "Eurodance",
  "Dream", "Southern Rock", "Comedy", "Cult", "Gangsta", "Top 40", "Christian Rap", "Pop/Funk", "Jungle", "Native American", "Cabaret",
  "New Wave", "Psychedelic", "Rave", "Showtunes", "Trailer", "Lo-Fi", "Tribal", "Acid Punk", "Acid Jazz", "Polka", "Retro", "Musical",
  "Rock & Roll", "Hard Rock"};
/* genre ID3 : « Rock », « (17) », « (17)Rock », « 17 » */
static void genre_norm(char *g, size_t n)
{
    const char *p = g;
    if (*p == '(' && p[1] >= '0' && p[1] <= '9') {
        int k = atoi(p + 1);
        const char *c = strchr(p, ')');
        if (c && c[1]) { memmove(g, c + 1, strlen(c + 1) + 1); return; }
        if (k >= 0 && k < 80) { snprintf(g, n, "%s", ID3G[k]); return; }
    } else if (*p >= '0' && *p <= '9') {
        int k = atoi(p), alld = 1;
        for (const char *q = p; *q; q++) if (*q < '0' || *q > '9') alld = 0;
        if (alld && k >= 0 && k < 80) snprintf(g, n, "%s", ID3G[k]);
    }
}

/* ---- FLAC / Vorbis comments */
static void vorbis_comments(const uint8_t *b, size_t n, tags_t *t)
{
    if (n < 8) return;
    uint32_t vl = le32(b);
    size_t p = 4 + vl;
    if (p + 4 > n) return;
    uint32_t cnt = le32(b + p);
    p += 4;
    for (uint32_t i = 0; i < cnt && p + 4 <= n; i++) {
        uint32_t l = le32(b + p);
        p += 4;
        if (p + l > n) break;
        const char *s = (const char *)b + p, *eq = memchr(s, '=', l);
        if (eq) {
            size_t kl = eq - s, vlen = l - kl - 1;
            const char *v = eq + 1;
            if (kl == 5 && !strncasecmp(s, "TITLE", 5)) setf(t->title, sizeof t->title, v, vlen);
            else if (kl == 6 && !strncasecmp(s, "ARTIST", 6)) setf(t->artist, sizeof t->artist, v, vlen);
            else if (kl == 5 && !strncasecmp(s, "ALBUM", 5)) setf(t->album, sizeof t->album, v, vlen);
            else if ((kl == 11 && !strncasecmp(s, "ALBUMARTIST", 11)) || (kl == 12 && !strncasecmp(s, "ALBUM ARTIST", 12)))
                setf(t->aartist, sizeof t->aartist, v, vlen);
            else if (kl == 5 && !strncasecmp(s, "GENRE", 5)) setf(t->genre, sizeof t->genre, v, vlen);
            else if ((kl == 4 && !strncasecmp(s, "DATE", 4)) || (kl == 4 && !strncasecmp(s, "YEAR", 4))) { char x[16]; setf(x, sizeof x, v, vlen); if (!t->year) t->year = year_of(x); }
            else if (kl == 11 && !strncasecmp(s, "TRACKNUMBER", 11)) { char x[16]; setf(x, sizeof x, v, vlen); t->trackno = atoi(x); }
            else if (kl == 10 && !strncasecmp(s, "DISCNUMBER", 10)) { char x[16]; setf(x, sizeof x, v, vlen); t->disc = atoi(x); }
        }
        p += l;
    }
}

static off_t id3v2_size(int fd)
{
    uint8_t h[10];
    if (pread_all(fd, h, 10, 0) || memcmp(h, "ID3", 3)) return 0;
    return 10 + synchsafe(h + 6) + ((h[5] & 0x10) ? 10 : 0);
}

static int parse_flac(int fd, tags_t *t)
{
    uint8_t h[4];
    off_t pos = id3v2_size(fd);
    if (pread_all(fd, h, 4, pos) || memcmp(h, "fLaC", 4)) return -1;
    pos += 4;
    for (int guard = 0; guard < 256; guard++) {
        if (pread_all(fd, h, 4, pos)) break;
        int last = h[0] >> 7, type = h[0] & 0x7f;
        uint32_t len = ((uint32_t)h[1] << 16) | (h[2] << 8) | h[3];
        pos += 4;
        if (type == 0 && len >= 18) {
            uint8_t si[34];
            if (pread_all(fd, si, 18, pos) == 0) {
                t->rate = ((uint32_t)si[10] << 12) | (si[11] << 4) | (si[12] >> 4);
                t->ch = ((si[12] >> 1) & 7) + 1;
                t->bits = (((si[12] & 1) << 4) | (si[13] >> 4)) + 1;
                uint64_t total = ((uint64_t)(si[13] & 0xf) << 32) | be32(si + 14);
                if (t->rate) t->dur_ms = (uint32_t)(total * 1000 / t->rate);
            }
        } else if (type == 4 && len > 8 && len <= (1u << 20)) {
            uint8_t *b = malloc(len);
            if (b && pread_all(fd, b, len, pos) == 0) vorbis_comments(b, len, t);
            free(b);
        }
        pos += len;
        if (last) break;
    }
    return 0;
}

/* ---- ID3v2 / MP3 */
static void put_utf8(char *d, size_t n, size_t *o, unsigned c)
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
static void id3_text(const uint8_t *b, size_t n, char *dst, size_t dn)
{
    size_t o = 0;
    dst[0] = 0;
    if (n < 1) return;
    int enc = b[0];
    b++; n--;
    if (enc == 0) { for (size_t i = 0; i < n && b[i]; i++) put_utf8(dst, dn, &o, b[i]); }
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
            put_utf8(dst, dn, &o, u);
        }
    }
    dst[o] = 0;
}

static const int BR1[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
static const int BR2[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};

static void mp3_duration(int fd, off_t start, off_t fsize, tags_t *t)
{
    uint8_t b[4096];
    ssize_t r = pread(fd, b, sizeof b, start);
    if (r < 64) return;
    for (ssize_t i = 0; i + 4 < r; i++) {
        if (b[i] != 0xFF || (b[i + 1] & 0xE0) != 0xE0) continue;
        int ver = (b[i + 1] >> 3) & 3, layer = (b[i + 1] >> 1) & 3, bri = b[i + 2] >> 4, sri = (b[i + 2] >> 2) & 3;
        if (ver == 1 || layer != 1 || bri == 0 || bri == 15 || sri == 3) continue;
        static const int SR[3][3] = {{44100, 48000, 32000}, {22050, 24000, 16000}, {11025, 12000, 8000}};
        int mpeg1 = ver == 3, row = ver == 3 ? 0 : ver == 2 ? 1 : 2;
        int rate = SR[row][sri], br = (mpeg1 ? BR1 : BR2)[bri], mono = (b[i + 3] >> 6) == 3;
        int spf = mpeg1 ? 1152 : 576;
        t->rate = rate;
        t->ch = mono ? 1 : 2;
        t->bits = 16;
        ssize_t x = i + 4 + (mpeg1 ? (mono ? 17 : 32) : (mono ? 9 : 17));
        if (x + 12 < r && (!memcmp(b + x, "Xing", 4) || !memcmp(b + x, "Info", 4)) && (b[x + 7] & 1)) {
            uint64_t frames = be32(b + x + 8);
            t->dur_ms = (uint32_t)(frames * spf * 1000 / rate);
            return;
        }
        ssize_t v = i + 4 + 32;
        if (v + 18 < r && !memcmp(b + v, "VBRI", 4)) {
            uint64_t frames = be32(b + v + 14);
            t->dur_ms = (uint32_t)(frames * spf * 1000 / rate);
            return;
        }
        if (br) t->dur_ms = (uint32_t)((uint64_t)(fsize - start - i) * 8 / br);   /* CBR : octets*8 / (kbit/s) = ms */
        return;
    }
}

static int parse_mp3(int fd, off_t fsize, tags_t *t)
{
    uint8_t h[10];
    off_t audio_start = 0;
    if (pread_all(fd, h, 10, 0) == 0 && !memcmp(h, "ID3", 3)) {
        int ver = h[3];
        uint32_t tsize = synchsafe(h + 6);
        off_t pos = 10, end = 10 + tsize;
        audio_start = end + ((h[5] & 0x10) ? 10 : 0);
        if (ver >= 3 && (h[5] & 0x40)) {
            uint8_t e[4];
            if (pread_all(fd, e, 4, pos) == 0) pos += ver == 4 ? synchsafe(e) : be32(e) + 4;
        }
        int hl = ver == 2 ? 6 : 10;
        while (pos + hl <= end) {
            uint8_t fh[10];
            if (pread_all(fd, fh, hl, pos) || !fh[0]) break;
            uint32_t sz = ver == 2 ? ((uint32_t)fh[3] << 16 | fh[4] << 8 | fh[5]) : ver == 4 ? synchsafe(fh + 4) : be32(fh + 4);
            if (sz == 0 || pos + hl + sz > (off_t)end) break;
            char id[5] = {0};
            memcpy(id, fh, ver == 2 ? 3 : 4);
            char *dst = NULL;
            size_t dn = 0;
            int num = 0, yr = 0;
            #define IS(a, b) (!strcmp(id, ver == 2 ? (a) : (b)))
            if (IS("TT2", "TIT2")) { dst = t->title; dn = sizeof t->title; }
            else if (IS("TP1", "TPE1")) { dst = t->artist; dn = sizeof t->artist; }
            else if (IS("TAL", "TALB")) { dst = t->album; dn = sizeof t->album; }
            else if (IS("TP2", "TPE2")) { dst = t->aartist; dn = sizeof t->aartist; }
            else if (IS("TRK", "TRCK")) num = 1;
            else if (IS("TPA", "TPOS")) num = 2;
            else if (IS("TCO", "TCON")) { dst = t->genre; dn = sizeof t->genre; }
            else if (IS("TYE", "TYER") || (ver >= 4 && !strcmp(id, "TDRC"))) yr = 1;
            if ((dst || num || yr) && sz <= 1024) {
                uint8_t buf[1024];
                if (pread_all(fd, buf, sz, pos + hl) == 0) {
                    char tmp[200];
                    id3_text(buf, sz, tmp, sizeof tmp);
                    if (dst) { setf(dst, dn, tmp, strlen(tmp)); if (dst == t->genre) genre_norm(t->genre, sizeof t->genre); }
                    else if (yr) { if (!t->year) t->year = year_of(tmp); }
                    else if (num == 1) t->trackno = atoi(tmp);
                    else t->disc = atoi(tmp);
                }
            }
            pos += hl + sz;
        }
    }
    if (!t->title[0]) {   /* ID3v1 */
        uint8_t v1[128];
        if (fsize > 128 && pread_all(fd, v1, 128, fsize - 128) == 0 && !memcmp(v1, "TAG", 3)) {
            char tmp[64];
            size_t o = 0;
            for (int i = 3; i < 33 && v1[i]; i++) put_utf8(tmp, sizeof tmp, &o, v1[i]);
            tmp[o] = 0; setf(t->title, sizeof t->title, tmp, o);
            o = 0; for (int i = 33; i < 63 && v1[i]; i++) put_utf8(tmp, sizeof tmp, &o, v1[i]);
            tmp[o] = 0; setf(t->artist, sizeof t->artist, tmp, o);
            o = 0; for (int i = 63; i < 93 && v1[i]; i++) put_utf8(tmp, sizeof tmp, &o, v1[i]);
            tmp[o] = 0; setf(t->album, sizeof t->album, tmp, o);
            if (!t->year) { char y[5]; memcpy(y, v1 + 93, 4); y[4] = 0; t->year = year_of(y); }
            if (!t->genre[0] && v1[127] < 80) snprintf(t->genre, sizeof t->genre, "%s", ID3G[v1[127]]);
        }
    }
    mp3_duration(fd, audio_start, fsize, t);
    return 0;
}

/* ---- WAV */
static int parse_wav(int fd, off_t fsize, tags_t *t)
{
    uint8_t h[12];
    if (pread_all(fd, h, 12, 0) || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return -1;
    off_t pos = 12;
    uint32_t ba = 0, rate = 0;
    uint64_t dsz = 0;
    while (pos + 8 <= fsize) {
        uint8_t ch[8];
        if (pread_all(fd, ch, 8, pos)) break;
        uint32_t sz = le32(ch + 4);
        if (!memcmp(ch, "fmt ", 4) && sz >= 16) {
            uint8_t f[16];
            if (pread_all(fd, f, 16, pos + 8) == 0) { t->ch = f[2] | (f[3] << 8); rate = le32(f + 4); ba = f[12] | (f[13] << 8); t->bits = f[14] | (f[15] << 8); }
        } else if (!memcmp(ch, "data", 4)) {
            dsz = sz;
            if (pos + 8 + dsz > (uint64_t)fsize) dsz = fsize - pos - 8;
        } else if (!memcmp(ch, "LIST", 4) && sz > 12 && sz < 8192) {
            uint8_t *b = malloc(sz);
            if (b && pread_all(fd, b, sz, pos + 8) == 0 && !memcmp(b, "INFO", 4)) {
                for (size_t p = 4; p + 8 <= sz;) {
                    uint32_t l = le32(b + p + 4);
                    if (p + 8 + l > sz) break;
                    const char *v = (const char *)b + p + 8;
                    if (!memcmp(b + p, "INAM", 4)) setf(t->title, sizeof t->title, v, strnlen(v, l));
                    else if (!memcmp(b + p, "IART", 4)) setf(t->artist, sizeof t->artist, v, strnlen(v, l));
                    else if (!memcmp(b + p, "IPRD", 4)) setf(t->album, sizeof t->album, v, strnlen(v, l));
                    else if (!memcmp(b + p, "ITRK", 4)) t->trackno = atoi(v);
                    else if (!memcmp(b + p, "IGNR", 4)) setf(t->genre, sizeof t->genre, v, strnlen(v, l));
                    else if (!memcmp(b + p, "ICRD", 4)) { if (!t->year) t->year = year_of(v); }
                    p += 8 + l + (l & 1);
                }
            }
            free(b);
        }
        pos += 8 + (off_t)sz + (sz & 1);
    }
    t->rate = rate;
    if (ba && rate) t->dur_ms = (uint32_t)(dsz / ba * 1000ull / rate);
    return 0;
}

static int fmt_of(const char *name)
{
    const char *e = strrchr(name, '.');
    if (!e) return 0;
    if (!strcasecmp(e, ".flac")) return FMT_FLAC;
    if (!strcasecmp(e, ".mp3")) return FMT_MP3;
    if (!strcasecmp(e, ".wav")) return FMT_WAV;
    static const char *const ff[] = {".m4a", ".mp4", ".aac", ".ogg", ".oga", ".opus", ".wma", ".ape", ".aif", ".aiff", ".aifc", ".dsf", ".dff", NULL};
    for (int i = 0; ff[i]; i++) if (!strcasecmp(e, ff[i])) return FMT_AAC;                 /* codec reel : sonde FFmpeg */
    return 0;
}
int fmt_by_ext(const char *name) { return fmt_of(name); }
int fmt_is_ff(int fmt) { return fmt >= FMT_ALAC; }

/* ------------------------------------------------------------ vues derivees */
static volatile int g_skip_the;
void lib_set_skip_the(int on) { g_skip_the = on ? 1 : 0; }
int lib_get_skip_the(void) { return g_skip_the; }
/* cle de tri : saute « The » en tete si l'option est active (le tri ne fusionne jamais « The X » et « X » : departage par le nom complet) */
static const char *sort_key(const char *s)
{
    if (g_skip_the && (s[0] | 32) == 't' && (s[1] | 32) == 'h' && (s[2] | 32) == 'e' && s[3] == ' ') {
        s += 4;
        while (*s == ' ') s++;
    }
    return s;
}
static int cmp_name(const char *a, const char *b)
{
    int c = fold_cmp(sort_key(a), sort_key(b));
    return c ? c : fold_cmp(a, b);
}
char lib_initial(const char *name)
{
    const unsigned char *p = (const unsigned char *)sort_key(name);
    if (!*p) return '#';
    int c = fold_cp(next_cp(&p));
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : '#';
}
static __thread lib_t *Sl;
static const char *grp_artist(const track_t *t) { return t->aartist ? LS(Sl, t->aartist) : LS(Sl, t->artist); }
static int cmp_title(const void *a, const void *b)
{
    const track_t *x = &Sl->tr[*(const int *)a], *y = &Sl->tr[*(const int *)b];
    int c = cmp_name(LS(Sl, x->title), LS(Sl, y->title));
    return c ? c : cmp_name(LS(Sl, x->artist), LS(Sl, y->artist));
}
static int cmp_album(const void *a, const void *b)
{
    const track_t *x = &Sl->tr[*(const int *)a], *y = &Sl->tr[*(const int *)b];
    int c = cmp_name(grp_artist(x), grp_artist(y));
    if (c) return c;
    c = cmp_name(LS(Sl, x->album), LS(Sl, y->album));
    if (c) return c;
    if (x->disc != y->disc) return (int)x->disc - (int)y->disc;
    if (x->trackno != y->trackno) return (int)x->trackno - (int)y->trackno;
    return cmp_name(LS(Sl, x->title), LS(Sl, y->title));
}
static int cmp_genre(const void *a, const void *b)
{
    const track_t *x = &Sl->tr[*(const int *)a], *y = &Sl->tr[*(const int *)b];
    int c = cmp_name(LS(Sl, x->genre), LS(Sl, y->genre));
    return c ? c : cmp_album(a, b);
}
static int cmp_albsorted(const void *a, const void *b)
{
    const alb_t *x = &Sl->albs[*(const int *)a], *y = &Sl->albs[*(const int *)b];
    int c = cmp_name(LS(Sl, x->name), LS(Sl, y->name));
    return c ? c : cmp_name(LS(Sl, x->artist), LS(Sl, y->artist));
}
static int cmp_recent(const void *a, const void *b)
{
    const track_t *x = &Sl->tr[*(const int *)a], *y = &Sl->tr[*(const int *)b];
    if (x->mtime != y->mtime) return x->mtime > y->mtime ? -1 : 1;
    return strcmp(LS(Sl, x->path), LS(Sl, y->path));
}
static int cmp_path(const void *a, const void *b)
{
    return strcmp(LS(Sl, Sl->tr[*(const int *)a].path), LS(Sl, Sl->tr[*(const int *)b].path));
}
static int cmp_dirtrk(const void *a, const void *b)
{
    const track_t *x = &Sl->tr[*(const int *)a], *y = &Sl->tr[*(const int *)b];
    if (x->dir != y->dir) return x->dir < y->dir ? -1 : 1;
    return fold_cmp(lib_basename(LS(Sl, x->path)), lib_basename(LS(Sl, y->path)));
}
static int cmp_dirdir(const void *a, const void *b)
{
    const dir_t *x = &Sl->dirs[*(const int *)a], *y = &Sl->dirs[*(const int *)b];
    if (x->parent != y->parent) return x->parent < y->parent ? -1 : 1;
    return fold_cmp(LS(Sl, x->name), LS(Sl, y->name));
}

static void lib_build_views(lib_t *l)
{
    Sl = l;
    int n = l->ntr;
    l->by_title = malloc(sizeof(int) * (n + 1));
    l->alb_tracks = malloc(sizeof(int) * (n + 1));
    for (int i = 0; i < n; i++) l->by_title[i] = l->alb_tracks[i] = i;
    qsort(l->by_title, n, sizeof(int), cmp_title);
    qsort(l->alb_tracks, n, sizeof(int), cmp_album);
    l->albs = malloc(sizeof(alb_t) * (n + 1));
    l->arts = malloc(sizeof(art_t) * (n + 1));
    l->nalbs = l->narts = 0;
    for (int i = 0; i < n; i++) {
        const track_t *t = &l->tr[l->alb_tracks[i]];
        int newalb = 1, newart = 1;
        if (i) {
            const track_t *p = &l->tr[l->alb_tracks[i - 1]];
            newart = fold_cmp(grp_artist(p), grp_artist(t)) != 0;
            newalb = newart || fold_cmp(LS(l, p->album), LS(l, t->album)) != 0;
        }
        if (newart) {
            art_t *a = &l->arts[l->narts++];
            a->name = t->aartist ? t->aartist : t->artist;
            a->a0 = l->nalbs; a->na = 0; a->ntr = 0;
        }
        if (newalb) {
            alb_t *b = &l->albs[l->nalbs++];
            b->name = t->album; b->artist = t->aartist ? t->aartist : t->artist; b->t0 = i; b->nt = 0; b->multi = 0;
            l->arts[l->narts - 1].na++;
        }
        l->albs[l->nalbs - 1].nt++;
        if (t->disc > 1) l->albs[l->nalbs - 1].multi = 1;
        l->arts[l->narts - 1].ntr++;
    }
    l->alb_sorted = malloc(sizeof(int) * (l->nalbs + 1));
    for (int i = 0; i < l->nalbs; i++) l->alb_sorted[i] = i;
    qsort(l->alb_sorted, l->nalbs, sizeof(int), cmp_albsorted);
    /* genres puis albums de chaque genre */
    l->gen_tracks = malloc(sizeof(int) * (n + 1));
    for (int i = 0; i < n; i++) l->gen_tracks[i] = i;
    qsort(l->gen_tracks, n, sizeof(int), cmp_genre);
    l->gens = malloc(sizeof(gen_t) * (n + 1));
    l->galbs = malloc(sizeof(galb_t) * (n + 1));
    l->ngens = l->ngalbs = 0;
    for (int i = 0; i < n; i++) {
        const track_t *t = &l->tr[l->gen_tracks[i]];
        int newgen = 1, newalb = 1;
        if (i) {
            const track_t *p = &l->tr[l->gen_tracks[i - 1]];
            newgen = fold_cmp(LS(l, p->genre), LS(l, t->genre)) != 0;
            newalb = newgen || fold_cmp(grp_artist(p), grp_artist(t)) != 0 || fold_cmp(LS(l, p->album), LS(l, t->album)) != 0;
        }
        if (newgen) { gen_t *g = &l->gens[l->ngens++]; g->name = t->genre; g->ga0 = l->ngalbs; g->nga = 0; g->ntr = 0; }
        if (newalb) {
            galb_t *b = &l->galbs[l->ngalbs++];
            b->name = t->album; b->artist = t->aartist ? t->aartist : t->artist; b->t0 = i; b->nt = 0; b->multi = 0;
            l->gens[l->ngens - 1].nga++;
        }
        l->galbs[l->ngalbs - 1].nt++;
        if (t->disc > 1) l->galbs[l->ngalbs - 1].multi = 1;
        l->gens[l->ngens - 1].ntr++;
    }
    /* derniers ajouts, recherche par chemin */
    int *tmp = malloc(sizeof(int) * (n + 1));
    for (int i = 0; i < n; i++) tmp[i] = i;
    qsort(tmp, n, sizeof(int), cmp_recent);
    l->nrecent = n < 200 ? n : 200;
    l->recent_add = malloc(sizeof(int) * (l->nrecent + 1));
    memcpy(l->recent_add, tmp, sizeof(int) * l->nrecent);
    free(tmp);
    l->by_path = malloc(sizeof(int) * (n + 1));
    for (int i = 0; i < n; i++) l->by_path[i] = i;
    qsort(l->by_path, n, sizeof(int), cmp_path);
    /* dossiers */
    int nd = l->ndirs;
    l->dv = calloc(nd + 1, sizeof(dv_t));
    l->dv_trks = malloc(sizeof(int) * (n + 1));
    l->dv_dirs = malloc(sizeof(int) * (nd + 1));
    for (int i = 0; i < n; i++) l->dv_trks[i] = i;
    qsort(l->dv_trks, n, sizeof(int), cmp_dirtrk);
    for (int i = 0; i < n; i++) {
        dv_t *d = &l->dv[l->tr[l->dv_trks[i]].dir];
        if (!d->nt) d->t0 = i;
        d->nt++;
        d->ntotal++;
    }
    for (int d = nd - 1; d > 0; d--)               /* parents crees avant leurs enfants */
        if (l->dirs[d].parent >= 0) l->dv[l->dirs[d].parent].ntotal += l->dv[d].ntotal;
    int *ord = malloc(sizeof(int) * (nd + 1)), k = 0;
    for (int d = 1; d < nd; d++) if (l->dv[d].ntotal > 0) ord[k++] = d;
    qsort(ord, k, sizeof(int), cmp_dirdir);
    for (int i = 0; i < k; i++) {
        l->dv_dirs[i] = ord[i];
        dv_t *p = &l->dv[l->dirs[ord[i]].parent];
        if (!p->nd) p->d0 = i;
        p->nd++;
    }
    free(ord);
    Sl = NULL;
}

static void free_views(lib_t *l)
{
    free(l->by_title); free(l->arts); free(l->albs); free(l->alb_tracks); free(l->dv); free(l->dv_dirs); free(l->dv_trks);
    free(l->alb_sorted); free(l->gens); free(l->galbs); free(l->gen_tracks); free(l->recent_add); free(l->by_path);
    l->by_title = NULL; l->arts = NULL; l->albs = NULL; l->alb_tracks = NULL; l->dv = NULL; l->dv_dirs = NULL; l->dv_trks = NULL;
    l->alb_sorted = NULL; l->gens = NULL; l->galbs = NULL; l->gen_tracks = NULL; l->recent_add = NULL; l->by_path = NULL;
}
void lib_rebuild_views(lib_t *l) { free_views(l); lib_build_views(l); }

int lib_find_path(const lib_t *l, const char *path)
{
    if (!l->by_path) {                               /* bibliotheque partielle : quelques centaines de pistes au plus */
        for (int i = 0; i < l->ntr; i++) if (!strcmp(path, LS(l, l->tr[i].path))) return i;
        return -1;
    }
    int lo = 0, hi = l->ntr - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        int c = strcmp(path, LS(l, l->tr[l->by_path[mid]].path));
        if (!c) return l->by_path[mid];
        if (c < 0) hi = mid - 1; else lo = mid + 1;
    }
    return -1;
}

void lib_ref(lib_t *l) { __atomic_add_fetch(&l->refs, 1, __ATOMIC_SEQ_CST); }
void lib_unref(lib_t *l)
{
    if (!l || __atomic_sub_fetch(&l->refs, 1, __ATOMIC_SEQ_CST) > 0) return;
    free(l->pool); free(l->tr); free(l->dirs);
    free_views(l);
    free(l);
}

/* --------------------------------------------------------- bibliotheques partielles (pistes en ligne, file melangee) */
typedef struct { char *p; size_t n, cap; int fail; } sbuf_t;
static uint32_t sb_add(sbuf_t *b, const char *s)
{
    if (!s || !*s) return 0;                         /* l'indice 0 est la chaine vide */
    size_t len = strlen(s) + 1;
    if (b->n + len > b->cap) {
        size_t cap = (b->cap + len) * 2;
        char *p = realloc(b->p, cap);
        if (!p) { b->fail = 1; return 0; }
        b->p = p; b->cap = cap;
    }
    memcpy(b->p + b->n, s, len);
    uint32_t at = (uint32_t)b->n;
    b->n += len;
    return at;
}
static lib_t *partial_new(int n, sbuf_t *b)
{
    lib_t *l = calloc(1, sizeof *l);
    if (!l) return NULL;
    l->refs = 1;
    l->tr = calloc((size_t)n + 1, sizeof(track_t));
    b->cap = 1024; b->n = 1; b->fail = 0;
    b->p = malloc(b->cap);
    if (!l->tr || !b->p) { free(l->tr); free(b->p); free(l); return NULL; }
    b->p[0] = 0;
    l->ntr = n;
    return l;
}
static lib_t *partial_done(lib_t *l, sbuf_t *b)
{
    l->pool = b->p; l->pool_n = b->n;
    if (!b->fail) return l;
    lib_unref(l);
    return NULL;
}
lib_t *lib_online(const otrack_t *v, int n)
{
    sbuf_t b;
    lib_t *l = partial_new(n, &b);
    if (!l) return NULL;
    for (int i = 0; i < n; i++) {
        track_t *t = &l->tr[i];
        t->path = sb_add(&b, v[i].path);
        t->title = sb_add(&b, v[i].title);
        t->artist = sb_add(&b, v[i].artist);
        t->album = sb_add(&b, v[i].album);
        t->genre = sb_add(&b, v[i].cover);
        t->aartist = sb_add(&b, v[i].page);
        t->dur_ms = v[i].dur_ms;
        t->mtime = v[i].album_id;
        t->trackno = (uint16_t)v[i].trackno;
        t->year = (uint16_t)v[i].year;
        t->pad = (uint8_t)v[i].flags;
        t->fmt = FMT_FLAC; t->ch = 2;
    }
    return partial_done(l, &b);
}
static void copy_track(lib_t *l, sbuf_t *b, int k, const lib_t *s, int i)
{
    track_t *t = &l->tr[k];
    const track_t *o = &s->tr[i];
    *t = *o;
    t->path = sb_add(b, LS(s, o->path));
    t->title = sb_add(b, LS(s, o->title));
    t->artist = sb_add(b, LS(s, o->artist));
    t->album = sb_add(b, LS(s, o->album));
    t->aartist = sb_add(b, LS(s, o->aartist));
    t->genre = sb_add(b, LS(s, o->genre));
    t->dir = 0;
}
lib_t *lib_compose(const lib_t *a, const int *ia, int na, const lib_t *bb, const int *ib, int nb)
{
    sbuf_t b;
    lib_t *l = partial_new(na + nb, &b);
    if (!l) return NULL;
    for (int i = 0; i < na; i++) copy_track(l, &b, i, a, ia[i]);
    for (int i = 0; i < nb; i++) copy_track(l, &b, na + i, bb, ib[i]);
    return partial_done(l, &b);
}

#define QTEXT_MAX 20000
static void field(FILE *f, const char *s)
{
    fputc('\t', f);
    for (; *s; s++) fputc(*s == '\t' || *s == '\n' || *s == '\r' ? ' ' : *s, f);
}
int qtext_save(const char *file, const lib_t *l, const int *idx, const int *rank, int n)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    for (int i = 0; i < n && i < QTEXT_MAX; i++) {
        const track_t *t = &l->tr[idx[i]];
        fprintf(f, "%d", rank[i]);
        field(f, LS(l, t->path));
        if (lib_is_online(LS(l, t->path))) {
            field(f, LS(l, t->title)); field(f, LS(l, t->artist)); field(f, LS(l, t->album));
            field(f, LS(l, t->genre)); field(f, LS(l, t->aartist));
            fprintf(f, "\t%u\t%u\t%u\t%u\t%u", t->dur_ms, t->mtime, t->trackno, t->year, t->pad);
        }
        fputc('\n', f);
    }
    int ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, file);
}
lib_t *qtext_load(const char *file, lib_t *main, const char *cur, int *qpos, int **idx, int **rank, int *n)
{
    FILE *f = fopen(file, "r");
    *idx = *rank = NULL;
    *n = 0;
    if (!f) return NULL;
    char *line = NULL, **keep = NULL;                  /* lignes des titres en ligne : leurs champs y pointent */
    size_t cap = 0;
    int cnt = 0, max = 0, nline = 0, at = -1, non = 0, onmax = 0;
    int *rk = NULL, *loc = NULL;                       /* loc[i] >= 0 : piste locale ; sinon -1 - titre en ligne */
    otrack_t *on = NULL;
    while (nline < QTEXT_MAX && getline(&line, &cap, f) > 0) {
        char *fld[12], *p = line;
        int nf = 0;
        line[strcspn(line, "\n")] = 0;
        while (nf < 12) {
            fld[nf++] = p;
            if (!(p = strchr(p, '\t'))) break;
            *p++ = 0;
        }
        int was = nline++;
        if (nf < 2) continue;
        int where;
        if (lib_is_online(fld[1])) {
            if (nf < 12) continue;
            if (non == onmax) {
                onmax = onmax * 2 + 16;
                on = realloc(on, sizeof *on * (size_t)onmax);
                keep = realloc(keep, sizeof *keep * (size_t)onmax);
                if (!on || !keep) goto fail;
            }
            otrack_t *o = &on[non];
            o->path = fld[1]; o->title = fld[2]; o->artist = fld[3]; o->album = fld[4]; o->cover = fld[5]; o->page = fld[6];
            o->dur_ms = (uint32_t)strtoul(fld[7], NULL, 10);
            o->album_id = (uint32_t)strtoul(fld[8], NULL, 10);
            o->trackno = atoi(fld[9]); o->year = atoi(fld[10]); o->flags = atoi(fld[11]);
            keep[non] = line;
            line = NULL; cap = 0;
            where = -1 - non++;
            fld[1] = (char *)o->path;
        } else {
            where = main ? lib_find_path(main, fld[1]) : -1;
            if (where < 0) continue;                   /* fichier disparu de la carte */
        }
        if (cnt == max) {
            max = max * 2 + 64;
            rk = realloc(rk, sizeof *rk * (size_t)max);
            loc = realloc(loc, sizeof *loc * (size_t)max);
            if (!rk || !loc) goto fail;
        }
        if (was == *qpos && !strcmp(fld[1], cur)) at = cnt;
        rk[cnt] = atoi(fld[0]);
        loc[cnt++] = where;
    }
    if (at < 0) goto fail;
    lib_t *use = NULL;
    if (!non) {
        use = main;
        lib_ref(use);
    } else {                                           /* melange : une bibliotheque partielle dans l'ordre de la file */
        lib_t *web = lib_online(on, non);
        sbuf_t b;
        use = web ? partial_new(cnt, &b) : NULL;
        if (use) {
            for (int i = 0; i < cnt; i++) copy_track(use, &b, i, loc[i] >= 0 ? main : web, loc[i] >= 0 ? loc[i] : -1 - loc[i]);
            use = partial_done(use, &b);
        }
        if (web) lib_unref(web);
        if (!use) goto fail;
        for (int i = 0; i < cnt; i++) loc[i] = i;
    }
    *qpos = at;
    *idx = loc; *rank = rk; *n = cnt;
    for (int i = 0; i < non; i++) free(keep[i]);
    free(keep); free(on); free(line);
    fclose(f);
    return use;
fail:
    for (int i = 0; i < non && keep; i++) free(keep[i]);
    free(keep); free(on); free(line); free(rk); free(loc);
    fclose(f);
    return NULL;
}

/* ------------------------------------------------------------------- index */
#define MAGIC "HBUI0003"
typedef struct { char magic[8]; uint32_t ntr, ndirs, pool_n, trsz, dirsz, nroots; } ihdr_t;

static int index_save(const lib_t *l, const char *file)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.tmp", file);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    ihdr_t h;
    memcpy(h.magic, MAGIC, 8);
    h.ntr = l->ntr; h.ndirs = l->ndirs; h.pool_n = (uint32_t)l->pool_n; h.trsz = sizeof(track_t); h.dirsz = sizeof(dir_t); h.nroots = l->nroots;
    int ok = fwrite(&h, sizeof h, 1, f) == 1 && fwrite(l->tr, sizeof(track_t), l->ntr, f) == (size_t)l->ntr &&
             fwrite(l->dirs, sizeof(dir_t), l->ndirs, f) == (size_t)l->ndirs && fwrite(l->pool, 1, l->pool_n, f) == l->pool_n;
    ok = (fclose(f) == 0) && ok;
    if (!ok) { unlink(tmp); return -1; }
    return rename(tmp, file);
}

lib_t *lib_load_index(const char *file)
{
    FILE *f = fopen(file, "rb");
    if (!f) return NULL;
    ihdr_t h;
    lib_t *l = NULL;
    if (fread(&h, sizeof h, 1, f) != 1 || memcmp(h.magic, MAGIC, 8) || h.trsz != sizeof(track_t) || h.dirsz != sizeof(dir_t)) goto bad;
    l = calloc(1, sizeof *l);
    l->refs = 1;
    l->ntr = h.ntr; l->ndirs = h.ndirs; l->pool_n = h.pool_n; l->nroots = h.nroots;
    l->tr = malloc(sizeof(track_t) * (h.ntr + 1));
    l->dirs = malloc(sizeof(dir_t) * (h.ndirs + 1));
    l->pool = malloc(h.pool_n + 1);
    if (fread(l->tr, sizeof(track_t), h.ntr, f) != h.ntr || fread(l->dirs, sizeof(dir_t), h.ndirs, f) != h.ndirs ||
        fread(l->pool, 1, h.pool_n, f) != h.pool_n)
        goto bad;
    l->pool[h.pool_n] = 0;
    for (uint32_t i = 0; i < h.ntr; i++) {           /* validation minimale des offsets */
        const track_t *t = &l->tr[i];
        if (t->path >= h.pool_n || t->title >= h.pool_n || t->artist >= h.pool_n || t->album >= h.pool_n || t->aartist >= h.pool_n || t->genre >= h.pool_n || t->dir >= h.ndirs) goto bad;
    }
    fclose(f);
    lib_build_views(l);
    return l;
bad:
    fclose(f);
    if (l) { free(l->tr); free(l->dirs); free(l->pool); free(l); }
    return NULL;
}

/* -------------------------------------------------------------------- scan */
typedef struct {
    pb_t pb;
    track_t *tr; int ntr, captr;
    dir_t *dirs; int nd, capd;
    lib_t *old;
    const track_t **osort; int nold;
    int reused, examined;
    int nroots;
} scan_t;

static pthread_mutex_t g_scan_mx = PTHREAD_MUTEX_INITIALIZER;
static lib_t *g_result;
static int g_examined, g_done = 1, g_evfd[2] = {-1, -1};
static double g_scan_dur;
static const char *g_roots[8];
static int g_nroots;
static lib_t *g_old;
static volatile int g_abort, g_rootfail;

uint32_t lib_sig(const lib_t *l)
{
    uint32_t h = 2166136261u ^ (uint32_t)l->ntr;
    for (size_t i = 0; i < l->pool_n; i++) h = (h ^ (uint8_t)l->pool[i]) * 16777619u;
    return h;
}
void scan_abort(void) { g_abort = 1; }
int scan_busy(void) { return !__atomic_load_n(&g_done, __ATOMIC_SEQ_CST); }

int scan_event_fd(void) { return g_evfd[0]; }
int scan_progress(int *done) { if (done) *done = __atomic_load_n(&g_done, __ATOMIC_SEQ_CST); return __atomic_load_n(&g_examined, __ATOMIC_SEQ_CST); }
double scan_last_duration(void) { return g_scan_dur; }
lib_t *scan_take_result(void)
{
    char b[16];
    while (read(g_evfd[0], b, sizeof b) > 0) {}
    pthread_mutex_lock(&g_scan_mx);
    lib_t *r = g_result;
    g_result = NULL;
    pthread_mutex_unlock(&g_scan_mx);
    return r;
}

static int add_dir(scan_t *s, const char *path, int parent)
{
    if (s->nd == s->capd) { s->capd = s->capd ? s->capd * 2 : 64; s->dirs = realloc(s->dirs, sizeof(dir_t) * s->capd); }
    dir_t *d = &s->dirs[s->nd];
    d->path = pb_add(&s->pb, path);
    d->name = path ? d->path + (uint32_t)(lib_basename(path) - path) : 0;
    d->parent = parent;
    return s->nd++;
}

static int cmp_oldpath(const void *a, const void *b)
{
    const track_t *x = *(const track_t *const *)a, *y = *(const track_t *const *)b;
    return strcmp(LS(g_old, x->path), LS(g_old, y->path));
}

/* fichier telecharge d'un serveur (Réseau/Artiste/Album/NN - Titre.ext) sans etiquettes, WAV le plus souvent : le chemin
 * garde ce que le serveur annoncait */
static void net_tags(const char *full, tags_t *tg)
{
    static const char root[] = NET_ROOT "/";
    if (strncmp(full, root, sizeof root - 1)) return;
    const char *a = full + sizeof root - 1, *b = strchr(a, '/'), *f = b ? strchr(b + 1, '/') : NULL;
    if (!f || strchr(f + 1, '/')) return;
    size_t al = (size_t)(f - b - 1);
    if (!tg->artist[0] && strncmp(a, "Inconnu/", 8)) setf(tg->artist, sizeof tg->artist, a, (size_t)(b - a));
    if (!tg->album[0] && !(al == 6 && !strncmp(b + 1, "Titres", 6))) setf(tg->album, sizeof tg->album, b + 1, al);
    if (!tg->title[0]) {
        const char *t = f + 1;
        int n = 0, k = 0;
        if (sscanf(t, "%d - %n", &n, &k) == 1 && k && n > 0) { t += k; if (!tg->trackno) tg->trackno = n; }
        const char *e = strrchr(t, '.');
        setf(tg->title, sizeof tg->title, t, e ? (size_t)(e - t) : strlen(t));
    }
}

static void add_file(scan_t *s, const char *full, const char *name, int dir, const struct stat *st)
{
    int fmt = fmt_of(name);
    if (s->ntr == s->captr) { s->captr = s->captr ? s->captr * 2 : 256; s->tr = realloc(s->tr, sizeof(track_t) * s->captr); }
    track_t *t = &s->tr[s->ntr];
    __atomic_add_fetch(&g_examined, 1, __ATOMIC_SEQ_CST);
    /* deja connu et inchange ? */
    if (s->nold) {
        int lo = 0, hi = s->nold - 1;
        while (lo <= hi) {
            int mid = (lo + hi) / 2;
            int c = strcmp(full, LS(s->old, s->osort[mid]->path));
            if (c == 0) {
                const track_t *o = s->osort[mid];
                if (o->mtime == (uint32_t)st->st_mtime && o->size == (uint32_t)st->st_size) {
                    *t = *o;
                    t->path = pb_add(&s->pb, full);
                    t->title = pb_add(&s->pb, LS(s->old, o->title));
                    t->artist = pb_add(&s->pb, LS(s->old, o->artist));
                    t->album = pb_add(&s->pb, LS(s->old, o->album));
                    t->aartist = pb_add(&s->pb, LS(s->old, o->aartist));
                    t->genre = pb_add(&s->pb, LS(s->old, o->genre));
                    t->dir = dir;
                    s->ntr++; s->reused++;
                    return;
                }
                break;
            }
            if (c < 0) hi = mid - 1; else lo = mid + 1;
        }
    }
    tags_t tg;
    memset(&tg, 0, sizeof tg);
    int fd = open(full, O_RDONLY);
    if (fd >= 0) {
        if (fmt == FMT_FLAC) parse_flac(fd, &tg);
        else if (fmt == FMT_MP3) parse_mp3(fd, st->st_size, &tg);
        else if (fmt == FMT_WAV) parse_wav(fd, st->st_size, &tg);
        close(fd);
    }
    if (fmt_is_ff(fmt)) {                                            /* FFmpeg : etiquettes, duree, codec reel */
        ffinfo_t fi;
        if (ffd_probe(full, &fi) == 0 && fi.fmt) {
            fmt = fi.fmt;
            snprintf(tg.title, sizeof tg.title, "%s", fi.title);
            snprintf(tg.artist, sizeof tg.artist, "%s", fi.artist);
            snprintf(tg.album, sizeof tg.album, "%s", fi.album);
            snprintf(tg.aartist, sizeof tg.aartist, "%s", fi.aartist);
            snprintf(tg.genre, sizeof tg.genre, "%s", fi.genre);
            genre_norm(tg.genre, sizeof tg.genre);
            tg.year = fi.year; tg.trackno = fi.trackno; tg.disc = fi.disc;
            tg.dur_ms = fi.dur_ms; tg.rate = fi.rate; tg.bits = fi.bits; tg.ch = fi.ch;
            if (!fi.bits && fi.kbps > 0) tg.bits = 0;
        } else {
            L("illisible (FFmpeg) : %s", full);
            return;                                                  /* fichier ignore */
        }
    }
    net_tags(full, &tg);
    char stem[192];
    if (!tg.title[0]) {
        setf(stem, sizeof stem, name, strlen(name));
        char *e = strrchr(stem, '.');
        if (e) *e = 0;
        snprintf(tg.title, sizeof tg.title, "%s", stem);
    }
    memset(t, 0, sizeof *t);
    t->path = pb_add(&s->pb, full);
    t->title = pb_add(&s->pb, tg.title);
    t->artist = pb_add(&s->pb, tg.artist);
    t->album = pb_add(&s->pb, tg.album);
    t->aartist = pb_add(&s->pb, tg.aartist);
    t->genre = pb_add(&s->pb, tg.genre);
    t->year = tg.year > 0 && tg.year < 10000 ? tg.year : 0;
    t->dir = dir;
    t->dur_ms = tg.dur_ms; t->rate = tg.rate;
    t->mtime = (uint32_t)st->st_mtime; t->size = (uint32_t)st->st_size;
    t->trackno = tg.trackno > 0 && tg.trackno < 65535 ? tg.trackno : 0;
    t->disc = tg.disc > 0 && tg.disc < 65535 ? tg.disc : 0;
    t->fmt = fmt; t->bits = tg.bits; t->ch = tg.ch;
    s->ntr++;
}

static void walk(scan_t *s, const char *path, int parent, int depth)
{
    DIR *d = opendir(path);
    if (!d) { if (depth == 0) g_rootfail = 1; return; }
    int di = add_dir(s, path, parent);
    struct dirent *e;
    while (!g_abort && (e = readdir(d))) {
        const char *n = e->d_name;
        if (n[0] == '.') continue;
        char full[512];
        if (snprintf(full, sizeof full, "%s/%s", path, n) >= (int)sizeof full) continue;
        int isdir = e->d_type == DT_DIR, isreg = e->d_type == DT_REG;
        struct stat st;
        if (e->d_type == DT_UNKNOWN || e->d_type == DT_LNK) {
            if (stat(full, &st)) continue;
            isdir = S_ISDIR(st.st_mode); isreg = S_ISREG(st.st_mode);
        } else if (isreg && fmt_of(n)) {
            if (stat(full, &st)) continue;
        }
        if (isdir && depth == 0 && !strcmp(n, "radio_logos")) continue;      /* images des stations (radio.c), pas de la musique */
        if (isdir) { if (depth < 12) walk(s, full, di, depth + 1); }
        else if (isreg && fmt_of(n)) add_file(s, full, n, di, &st);
    }
    closedir(d);
}

static void *scan_thread(void *arg)
{
    (void)arg;
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), 15);
    double t0 = mono();
    scan_t s;
    memset(&s, 0, sizeof s);
    pb_init(&s.pb);
    s.old = g_old;
    if (g_old && g_old->ntr) {
        s.osort = malloc(sizeof(track_t *) * g_old->ntr);
        for (int i = 0; i < g_old->ntr; i++) s.osort[i] = &g_old->tr[i];
        s.nold = g_old->ntr;
        qsort(s.osort, s.nold, sizeof(track_t *), cmp_oldpath);
    }
    add_dir(&s, NULL, -1);                      /* racine virtuelle */
    for (int r = 0; r < g_nroots; r++) walk(&s, g_roots[r], 0, 0);
    free(s.osort);
    if (g_abort || g_rootfail) {                /* racine illisible (carte retiree / USB) ou arret demande : ne rien publier */
        L("scan : %s, resultat ignore", g_abort ? "interrompu" : "racine illisible");
        free(s.pb.p); free(s.tr); free(s.dirs);
        if (g_old) lib_unref(g_old);
        g_old = NULL;
        g_scan_dur = mono() - t0;
        __atomic_store_n(&g_done, 1, __ATOMIC_SEQ_CST);
        if (write(g_evfd[1], "s", 1) < 0) {}
        return NULL;
    }
    int changed = !g_old || s.ntr != g_old->ntr || s.reused != s.ntr || s.nd != g_old->ndirs;
    L("scan : %d fichiers, %d reutilises, %d analyses, %d dossiers, %.2f s%s", s.ntr, s.reused, s.ntr - s.reused, s.nd,
      mono() - t0, changed ? "" : " (inchange)");
    if (changed) {
        lib_t *l = calloc(1, sizeof *l);
        l->refs = 1;
        l->pool = s.pb.p; l->pool_n = s.pb.n;
        l->tr = s.tr; l->ntr = s.ntr; l->dirs = s.dirs; l->ndirs = s.nd; l->nroots = g_nroots;
        lib_build_views(l);
        if (index_save(l, INDEX_FILE)) L("index : ecriture impossible (%s)", strerror(errno));
        else L("index : %d pistes, %d albums, %d artistes ecrits (%zu Ko de chaines)", l->ntr, l->nalbs, l->narts, l->pool_n / 1024);
        pthread_mutex_lock(&g_scan_mx);
        if (g_result) lib_unref(g_result);
        g_result = l;
        pthread_mutex_unlock(&g_scan_mx);
    } else {
        free(s.pb.p); free(s.tr); free(s.dirs);
    }
    g_scan_dur = mono() - t0;
    __atomic_store_n(&g_done, 1, __ATOMIC_SEQ_CST);
    if (write(g_evfd[1], "s", 1) < 0) {}
    return NULL;
}

void scan_start(const char **roots, int nroots, lib_t *old)
{
    static pthread_t th;
    if (scan_busy()) { L("scan : deja en cours"); return; }
    if (g_evfd[0] < 0) {
        if (pipe(g_evfd) == 0) for (int i = 0; i < 2; i++) { int f = fcntl(g_evfd[i], F_GETFL); fcntl(g_evfd[i], F_SETFL, f | O_NONBLOCK); }
    }
    mkdir(DATA_DIR, 0755);
    for (int i = 0; i < nroots && i < 8; i++) g_roots[i] = roots[i];
    g_nroots = nroots > 8 ? 8 : nroots;
    g_old = old;
    if (old) lib_ref(old);
    g_examined = 0;
    g_abort = 0; g_rootfail = 0;
    g_done = 0;
    pthread_create(&th, NULL, scan_thread, NULL);
    pthread_detach(th);
}

/* ================================================================== playlists M3U/M3U8 (lecture) */
static void norm_path(char *out, size_t n, const char *in)
{
    char tmp[640], *seg[96], *sv;
    int ns = 0;
    snprintf(tmp, sizeof tmp, "%s", in);
    for (char *t = strtok_r(tmp, "/", &sv); t; t = strtok_r(NULL, "/", &sv)) {
        if (!strcmp(t, ".")) continue;
        if (!strcmp(t, "..")) { if (ns) ns--; continue; }
        if (ns < 96) seg[ns++] = t;
    }
    size_t o = 0;
    out[0] = 0;
    for (int i = 0; i < ns && o + 1 < n; i++) o += snprintf(out + o, n - o, "/%s", seg[i]);
    if (!o) snprintf(out, n, "/");
}
/* la carte (vfat/exfat) ignore la casse, comme l'interface HiBy d'origine : dernier recours, seulement en cas d'echec exact */
static int find_path_nocase(const lib_t *l, const char *path)
{
    for (int i = 0; i < l->ntr; i++) if (!strcasecmp(path, LS(l, l->tr[i].path))) return i;
    return -1;
}
static int resolve_line(const lib_t *l, const char *dir, const char *line)
{
    char b[640], c[700], d[700];
    snprintf(b, sizeof b, "%s", line);
    for (char *p = b; *p; p++) if (*p == '\\') *p = '/';
    const char *s = b;
    if (!strncmp(s, "file://", 7)) s += 7;
    /* playlists de l'interface HiBy d'origine : « a:\Music\x.flac » = depuis la racine de la carte */
    if (((s[0] | 0x20) >= 'a' && (s[0] | 0x20) <= 'z') && s[1] == ':') { s += 2; while (*s == '/') s++; }
    if (s[0] == '/') norm_path(c, sizeof c, s);
    else { snprintf(d, sizeof d, "%s/%s", dir, s); norm_path(c, sizeof c, d); }
    int i = lib_find_path(l, c);
    if (i < 0 && s[0] != '/') {                       /* chemin relatif a la racine de la carte */
        snprintf(d, sizeof d, "/mnt/sd_0/%s", s);
        norm_path(c, sizeof c, d);
        i = lib_find_path(l, c);
    }
    if (i < 0) i = find_path_nocase(l, c);
    return i;
}
static int pl_count(const lib_t *l, const char *plpath);
static int cmp_plinfo(const void *a, const void *b) { return fold_cmp(((const pl_info_t *)a)->name, ((const pl_info_t *)b)->name); }
int pl_list(const lib_t *l, const char *dir, pl_info_t **out)
{
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    pl_info_t *a = malloc(sizeof(pl_info_t) * 64);
    struct dirent *e;
    while (n < 64 && (e = readdir(d))) {
        const char *nm = e->d_name, *x = strrchr(nm, '.');
        if (nm[0] == '.' || !x || (strcasecmp(x, ".m3u") && strcasecmp(x, ".m3u8"))) continue;
        pl_info_t *p = &a[n];
        snprintf(p->path, sizeof p->path, "%s/%s", dir, nm);
        setf(p->name, sizeof p->name, nm, (size_t)(x - nm));
        p->n = pl_count(l, p->path);
        n++;
    }
    closedir(d);
    qsort(a, n, sizeof *a, cmp_plinfo);
    *out = a;
    return n;
}

/* ============================================================== historique des titres joues */
#define HIST_MAX 50
#define HIST_FILE DATA_DIR "/history"
static char hist_p[HIST_MAX][400];
static int hist_cnt;
void rec_load(void)
{
    hist_cnt = 0;
    FILE *f = fopen(HIST_FILE, "r");
    if (!f) return;
    char l[420];
    while (hist_cnt < HIST_MAX && fgets(l, sizeof l, f)) {
        size_t k = strlen(l);
        while (k && (l[k - 1] == '\n' || l[k - 1] == '\r')) l[--k] = 0;
        if (k) snprintf(hist_p[hist_cnt++], sizeof hist_p[0], "%s", l);
    }
    fclose(f);
}
void rec_push(const char *path)
{
    if (!path || !*path) return;
    if (hist_cnt && !strcmp(hist_p[0], path)) return;
    int at = hist_cnt < HIST_MAX ? hist_cnt : HIST_MAX - 1;
    for (int i = 0; i < hist_cnt; i++) if (!strcmp(hist_p[i], path)) { at = i; break; }
    if (at == hist_cnt) hist_cnt++;
    memmove(hist_p[1], hist_p[0], sizeof hist_p[0] * at);
    snprintf(hist_p[0], sizeof hist_p[0], "%s", path);
    char tmp[] = HIST_FILE ".tmp";
    FILE *f = fopen(tmp, "w");
    if (!f) return;
    for (int i = 0; i < hist_cnt; i++) fprintf(f, "%s\n", hist_p[i]);
    int bad = fflush(f) || ferror(f);
    fclose(f);
    if (bad || rename(tmp, HIST_FILE)) unlink(tmp);
}
int rec_resolve(const lib_t *l, int **idx)
{
    int *a = malloc(sizeof(int) * (hist_cnt + 1)), n = 0;
    for (int i = 0; i < hist_cnt; i++) {
        int t = lib_find_path(l, hist_p[i]);
        if (t >= 0) a[n++] = t;
    }
    *idx = a;
    return n;
}

/* ============================================================== edition des playlists M3U/M3U8 */
/* Modele : en-tete, puis entrees {lignes « # » precedentes (EXTINF, commentaires), ligne de chemin}. Les entrees dont le chemin
   n'est pas resolu dans la bibliotheque sont conservees telles quelles (rien n'est perdu a l'edition) ; les positions passees aux
   fonctions sont celles de la liste affichee (entrees resolues seulement). Reecriture atomique (fichier .tmp puis rename). */
typedef struct { char *pre, *path; int idx; } ple_t;      /* idx : piste de la carte ; -1 introuvable ; -2 titre d'un serveur */
typedef struct { ple_t *e; int n, cap; } plf_t;

static void plf_free(plf_t *p)
{
    for (int i = 0; i < p->n; i++) { free(p->e[i].pre); free(p->e[i].path); }
    free(p->e);
    p->e = NULL; p->n = p->cap = 0;
}
static int plf_push(plf_t *p, char *pre, char *path, int idx)
{
    if (p->n == p->cap) {
        int nc = p->cap ? p->cap * 2 : 64;
        ple_t *ne = realloc(p->e, sizeof(ple_t) * nc);
        if (!ne) return -1;
        p->e = ne; p->cap = nc;
    }
    p->e[p->n++] = (ple_t){pre, path, idx};
    return 0;
}
static void plf_dir(const char *plpath, char *dir, size_t n)
{
    snprintf(dir, n, "%s", plpath);
    char *sl = strrchr(dir, '/');
    if (sl) *sl = 0; else snprintf(dir, n, ".");
}
#define PL_TAG "#TIERCE:\t"
#define PL_LINE 1600
static int pl_net_path(const char *p) { return (!strncmp(p, "nv:", 3) || !strncmp(p, "dl:", 3)) && p[3]; }
/* ligne « #TIERCE: » de l'entree -> titre en ligne ; les champs pointent dans buf */
static int pl_net_parse(const char *pre, const char *path, char *buf, size_t n, otrack_t *o)
{
    const char *s = pre ? strstr(pre, PL_TAG) : NULL;
    if (!s) return -1;
    s += strlen(PL_TAG);
    snprintf(buf, n, "%.*s", (int)strcspn(s, "\n"), s);
    char *f[10], *p = buf;
    int nf = 0;
    while (nf < 10) { f[nf++] = p; if (!(p = strchr(p, '\t'))) break; *p++ = 0; }
    if (nf < 10) return -1;
    o->path = path; o->title = f[0]; o->artist = f[1]; o->album = f[2]; o->cover = f[3]; o->page = f[4];
    o->dur_ms = (uint32_t)strtoul(f[5], NULL, 10); o->album_id = (uint32_t)strtoul(f[6], NULL, 10);
    o->trackno = atoi(f[7]); o->year = atoi(f[8]); o->flags = atoi(f[9]);
    return 0;
}
static int plf_read(const lib_t *l, const char *plpath, plf_t *p)
{
    memset(p, 0, sizeof *p);
    FILE *f = fopen(plpath, "r");
    if (!f) return errno == ENOENT ? 0 : -1;
    char dir[320], line[PL_LINE], *pre = NULL;
    size_t prelen = 0;
    int first = 1;
    plf_dir(plpath, dir, sizeof dir);
    while (fgets(line, sizeof line, f)) {
        char *s = line;
        if (first && !memcmp(s, "\xEF\xBB\xBF", 3)) s += 3;
        first = 0;
        size_t k = strlen(s);
        while (k && (s[k - 1] == '\n' || s[k - 1] == '\r' || s[k - 1] == ' ')) s[--k] = 0;
        if (!k) continue;
        if (s[0] == '#') {
            if (!strncasecmp(s, "#EXTM3U", 7)) continue;
            pre = realloc(pre, prelen + k + 2);
            memcpy(pre + prelen, s, k); pre[prelen + k] = '\n'; pre[prelen + k + 1] = 0; prelen += k + 1;
            continue;
        }
        int idx;
        if (pl_net_path(s)) {
            char buf[PL_LINE];
            otrack_t o;
            idx = pl_net_parse(pre, s, buf, sizeof buf, &o) ? -1 : -2;
        } else idx = resolve_line(l, dir, s);
        plf_push(p, pre, strdup(s), idx);
        pre = NULL; prelen = 0;
    }
    free(pre);
    fclose(f);
    return 0;
}
/* chemin de `abs` relatif a `dir` si les deux partagent au moins 2 segments (ex. /mnt/sd_0), sinon absolu */
static void rel_path(const char *dir, const char *abs, char *out, size_t n)
{
    char d[340], a[700], *ds[48], *as[48], *sv;
    int nd = 0, na = 0, common = 0;
    snprintf(d, sizeof d, "%s", dir);
    snprintf(a, sizeof a, "%s", abs);
    for (char *t = strtok_r(d, "/", &sv); t && nd < 48; t = strtok_r(NULL, "/", &sv)) ds[nd++] = t;
    for (char *t = strtok_r(a, "/", &sv); t && na < 48; t = strtok_r(NULL, "/", &sv)) as[na++] = t;
    while (common < nd && common < na - 1 && !strcmp(ds[common], as[common])) common++;
    if (common < 2) { snprintf(out, n, "%s", abs); return; }
    size_t o = 0;
    out[0] = 0;
    for (int i = common; i < nd; i++) o += snprintf(out + o, n - o, "../");
    for (int i = common; i < na && o < n; i++) o += snprintf(out + o, n - o, "%s%s", i > common ? "/" : "", as[i]);
}
static int plf_write(const char *plpath, const plf_t *p)
{
    char tmp[340];
    snprintf(tmp, sizeof tmp, "%s.tmp", plpath);
    FILE *f = fopen(tmp, "w");
    if (!f) return -1;
    fputs("#EXTM3U\n", f);
    for (int i = 0; i < p->n; i++) {
        if (p->e[i].pre) fputs(p->e[i].pre, f);
        fputs(p->e[i].path, f);
        fputc('\n', f);
    }
    fflush(f);
    int bad = ferror(f);
    fsync(fileno(f));
    if (fclose(f) || bad) { unlink(tmp); return -1; }
    if (rename(tmp, plpath)) { unlink(tmp); return -1; }
    return 0;
}
static int mkdir_p(const char *d)
{
    char t[320];
    snprintf(t, sizeof t, "%s", d);
    for (char *q = t + 1; *q; q++)
        if (*q == '/') { *q = 0; mkdir(t, 0777); *q = '/'; }
    if (mkdir(t, 0777) && errno != EEXIST) return -1;
    return 0;
}
/* nom de fichier sain a partir d'un nom saisi */
static void pl_clean_name(char *out, size_t n, const char *in)
{
    size_t o = 0;
    for (const char *q = in; *q && o + 1 < n; q++) {
        unsigned char c = (unsigned char)*q;
        if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|') c = ' ';
        if (c == ' ' && (o == 0 || out[o - 1] == ' ')) continue;
        out[o++] = (char)c;
    }
    while (o && (out[o - 1] == ' ' || out[o - 1] == '.')) o--;
    out[o] = 0;
    if (!o) snprintf(out, n, "Playlist");
}
int pl_create(const char *dir, const char *name, char *outpath, size_t n)
{
    char c[96];
    pl_clean_name(c, sizeof c, name);
    if (mkdir_p(dir)) return -1;
    for (int k = 1; k < 100; k++) {
        if (k == 1) snprintf(outpath, n, "%s/%s.m3u8", dir, c);
        else snprintf(outpath, n, "%s/%s (%d).m3u8", dir, c, k);
        char alt[340];
        snprintf(alt, sizeof alt, "%.*s.m3u", (int)strlen(outpath) - 5, outpath);
        if (access(outpath, F_OK) && access(alt, F_OK)) {
            plf_t p = {0};
            return plf_write(outpath, &p);
        }
    }
    return -1;
}
int pl_append(const lib_t *l, const char *plpath, const int *idx, int n)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return -1;
    char dir[320];
    plf_dir(plpath, dir, sizeof dir);
    for (int i = 0; i < n; i++) {
        const track_t *t = &l->tr[idx[i]];
        const char *path = LS(l, t->path);
        int net = lib_is_online(path);
        if (net && !pl_net_path(path)) continue;       /* Jamendo, Audius : pas dans les playlists */
        char rp[700], pre[PL_LINE];
        if (net) snprintf(rp, sizeof rp, "%s", path); else rel_path(dir, path, rp, sizeof rp);
        const char *ar = LS(l, t->artist), *ti = LS(l, t->title);
        char head[420];
        if (*ar) snprintf(head, sizeof head, "#EXTINF:%u,%s - %s", (t->dur_ms + 500) / 1000, ar, ti);
        else snprintf(head, sizeof head, "#EXTINF:%u,%s", (t->dur_ms + 500) / 1000, ti);
        for (char *c = head; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
        int o = snprintf(pre, sizeof pre, "%s\n", head);
        if (net) {
            const uint32_t s[5] = {t->title, t->artist, t->album, t->genre, t->aartist};
            o += snprintf(pre + o, sizeof pre - o, "#TIERCE:");
            for (int k = 0; k < 5 && o < (int)sizeof pre - 80; k++) {
                pre[o++] = '\t';
                for (const char *c = LS(l, s[k]); *c && o < (int)sizeof pre - 80; c++) pre[o++] = *c == '\t' || *c == '\n' || *c == '\r' ? ' ' : *c;
            }
            snprintf(pre + o, sizeof pre - o, "\t%u\t%u\t%u\t%u\t%u\n", t->dur_ms, t->mtime, t->trackno, t->year, t->pad);
        }
        plf_push(&p, strdup(pre), strdup(rp), net ? -2 : idx[i]);
    }
    int r = plf_write(plpath, &p);
    plf_free(&p);
    return r;
}
int pl_eligible(const lib_t *l, const int *idx, int n)
{
    int c = 0;
    for (int i = 0; i < n; i++) {
        const char *path = LS(l, l->tr[idx[i]].path);
        c += !lib_is_online(path) || pl_net_path(path);
    }
    return c;
}
static int pl_count(const lib_t *l, const char *plpath)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return 0;
    int c = 0;
    for (int i = 0; i < p.n; i++) c += p.e[i].idx != -1;
    plf_free(&p);
    return c;
}
/* piste de la carte qui est la copie telechargee d'une entree reseau, ou -1 */
static int pl_card_idx(const lib_t *l, const ple_t *e, pl_card_t card)
{
    char buf[PL_LINE], file[800];
    otrack_t o;
    if (!card || pl_net_parse(e->pre, e->path, buf, sizeof buf, &o) || !card(&o, file, sizeof file)) return -1;
    return lib_find_path(l, file);
}
lib_t *pl_load_lib(lib_t *main, const char *plpath, pl_card_t card, int **idx, int *n)
{
    *idx = NULL; *n = 0;
    plf_t p;
    if (!main || plf_read(main, plpath, &p) < 0) return NULL;
    int *loc = malloc(sizeof(int) * (size_t)(p.n + 1)), cnt = 0, non = 0;     /* >= 0 : carte ; sinon -1 - titre en ligne */
    otrack_t *on = malloc(sizeof *on * (size_t)(p.n + 1));
    char **keep = calloc((size_t)p.n + 1, sizeof *keep);
    lib_t *use = NULL;
    if (!loc || !on || !keep) goto out;
    for (int i = 0; i < p.n; i++) {
        const ple_t *e = &p.e[i];
        if (e->idx >= 0) { loc[cnt++] = e->idx; continue; }
        if (e->idx != -2) continue;
        int have = pl_card_idx(main, e, card);
        if (have >= 0) { loc[cnt++] = have; continue; }        /* deja telecharge : lu sur la carte */
        keep[non] = malloc(PL_LINE);
        if (!keep[non] || pl_net_parse(e->pre, e->path, keep[non], PL_LINE, &on[non])) continue;
        loc[cnt++] = -1 - non++;
    }
    if (!non) {
        use = main;
        lib_ref(use);
    } else {
        lib_t *web = lib_online(on, non);
        sbuf_t b;
        use = web ? partial_new(cnt, &b) : NULL;
        if (use) {
            for (int i = 0; i < cnt; i++) copy_track(use, &b, i, loc[i] >= 0 ? main : web, loc[i] >= 0 ? loc[i] : -1 - loc[i]);
            use = partial_done(use, &b);
        }
        if (web) lib_unref(web);
        if (!use) goto out;
        for (int i = 0; i < cnt; i++) loc[i] = i;
    }
    *idx = loc; *n = cnt;
    loc = NULL;
out:
    for (int i = 0; keep && i <= p.n; i++) free(keep[i]);
    free(keep); free(on); free(loc);
    plf_free(&p);
    return use;
}
/* titres de idx que la playlist n'a pas encore (une copie telechargee vaut le titre du serveur) ; -1 si elle est illisible */
int pl_missing(const lib_t *main, const char *plpath, const lib_t *l, const int *idx, int n, pl_card_t card, int *out)
{
    plf_t p;
    if (!main || plf_read(main, plpath, &p) < 0) return -1;
    int *have = malloc(sizeof(int) * (size_t)(p.n + 1)), k = 0;
    if (!have) { plf_free(&p); return -1; }
    for (int i = 0; i < p.n; i++) have[i] = p.e[i].idx == -2 ? pl_card_idx(main, &p.e[i], card) : p.e[i].idx;
    for (int j = 0; j < n; j++) {
        const char *path = LS(l, l->tr[idx[j]].path);
        int net = pl_net_path(path), ti = net ? -1 : lib_find_path(main, path), dup = 0;
        for (int i = 0; i < p.n && !dup; i++) dup = net ? p.e[i].idx == -2 && !strcmp(p.e[i].path, path) : ti >= 0 && have[i] == ti;
        if (!dup) out[k++] = idx[j];
    }
    free(have);
    plf_free(&p);
    return k;
}
int pl_find(const lib_t *l, const char *plpath, const char *trk, pl_card_t card)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return -1;
    int net = pl_net_path(trk), ti = net ? -1 : lib_find_path(l, trk), k = 0, r = -1;
    for (int i = 0; i < p.n && r < 0; i++) {
        const ple_t *e = &p.e[i];
        if (e->idx == -1) continue;
        int same = net ? e->idx == -2 && !strcmp(e->path, trk) : ti >= 0 && (e->idx >= 0 ? e->idx == ti : pl_card_idx(l, e, card) == ti);
        if (same) r = k;
        k++;
    }
    plf_free(&p);
    return r;
}
int pl_net_of(const lib_t *l, const char *plpath, int k, char *out, size_t n)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return -1;
    int seen = 0, r = -1;
    for (int i = 0; i < p.n; i++) {
        if (p.e[i].idx == -1) continue;
        if (seen++ != k) continue;
        if (p.e[i].idx == -2) { snprintf(out, n, "%s", p.e[i].path); r = 0; }
        break;
    }
    plf_free(&p);
    return r;
}
int pl_remove(const lib_t *l, const char *plpath, int k)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return -1;
    int r = -1, seen = 0;
    for (int i = 0; i < p.n; i++) {
        if (p.e[i].idx == -1) continue;
        if (seen++ != k) continue;
        free(p.e[i].pre); free(p.e[i].path);
        memmove(p.e + i, p.e + i + 1, sizeof(ple_t) * (p.n - i - 1));
        p.n--;
        r = plf_write(plpath, &p);
        break;
    }
    plf_free(&p);
    return r;
}
int pl_move(const lib_t *l, const char *plpath, int from, int to)
{
    plf_t p;
    if (plf_read(l, plpath, &p) < 0) return -1;
    int *slot = malloc(sizeof(int) * (p.n + 1)), m = 0, r = -1;
    for (int i = 0; i < p.n; i++) if (p.e[i].idx != -1) slot[m++] = i;
    if (from >= 0 && to >= 0 && from < m && to < m && from != to) {
        ple_t *seq = malloc(sizeof(ple_t) * m);
        for (int i = 0; i < m; i++) seq[i] = p.e[slot[i]];
        ple_t v = seq[from];
        if (from < to) memmove(seq + from, seq + from + 1, sizeof(ple_t) * (to - from));
        else memmove(seq + to + 1, seq + to, sizeof(ple_t) * (from - to));
        seq[to] = v;
        for (int i = 0; i < m; i++) p.e[slot[i]] = seq[i];
        free(seq);
        r = plf_write(plpath, &p);
    }
    free(slot);
    plf_free(&p);
    return r;
}
int pl_rename(const char *plpath, const char *newname, char *outpath, size_t n)
{
    char dir[320], c[96];
    plf_dir(plpath, dir, sizeof dir);
    const char *ext = strrchr(plpath, '.');
    pl_clean_name(c, sizeof c, newname);
    snprintf(outpath, n, "%s/%s%s", dir, c, ext ? ext : ".m3u8");
    if (!strcmp(outpath, plpath)) return 0;
    if (!access(outpath, F_OK)) return -2;                  /* existe deja */
    return rename(plpath, outpath) ? -1 : 0;
}
int pl_delete(const char *plpath) { return unlink(plpath) ? -1 : 0; }

/* ======================================================================== recherche */
typedef struct { int n; int w[4][48]; int len[4]; } qry_t;
static int fold_str(const char *s, int *out, int max)
{
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p && n < max) out[n++] = fold_cp(next_cp(&p));
    return n;
}
static void qry_parse(qry_t *q, const char *s)
{
    memset(q, 0, sizeof *q);
    char t[96];
    snprintf(t, sizeof t, "%s", s);
    char *sv;
    for (char *w = strtok_r(t, " ", &sv); w && q->n < 4; w = strtok_r(NULL, " ", &sv)) {
        q->len[q->n] = fold_str(w, q->w[q->n], 48);
        if (q->len[q->n]) q->n++;
    }
}
/* 0 : pas de correspondance ; 1 : tous les mots trouves ; 2 : ... et le premier mot au debut du texte */
static int qry_match(const qry_t *q, const char *a, const char *b)
{
    int h[300], hn = fold_str(a, h, 200);
    if (b && *b) { h[hn++] = ' '; hn += fold_str(b, h + hn, 299 - hn); }
    int prefix = 0;
    for (int k = 0; k < q->n; k++) {
        int ok = 0;
        for (int i = 0; i + q->len[k] <= hn && !ok; i++) {
            int j = 0;
            while (j < q->len[k] && h[i + j] == q->w[k][j]) j++;
            if (j == q->len[k]) { ok = 1; if (k == 0 && i == 0) prefix = 1; }
        }
        if (!ok) return 0;
    }
    return prefix ? 2 : 1;
}
int lib_match(const char *query, const char *a, const char *b)
{
    qry_t q;
    qry_parse(&q, query);
    return q.n && qry_match(&q, a, b);
}
void search_free(search_t *r) { free(r->art); free(r->alb); free(r->trk); memset(r, 0, sizeof *r); }
void lib_search(const lib_t *l, const char *query, search_t *r)
{
    qry_t q;
    memset(r, 0, sizeof *r);
    qry_parse(&q, query);
    if (!l || !q.n) return;
    r->art = malloc(sizeof(int) * SEARCH_MAX_ART);
    r->alb = malloc(sizeof(int) * SEARCH_MAX_ALB);
    r->trk = malloc(sizeof(int) * SEARCH_MAX_TRK);
    for (int pass = 2; pass >= 1; pass--) {                    /* d'abord les debuts de mot, puis le reste */
        for (int i = 0; i < l->narts; i++)
            if (r->nart < SEARCH_MAX_ART && qry_match(&q, LS(l, l->arts[i].name), NULL) == pass) r->art[r->nart++] = i;
        for (int k = 0; k < l->nalbs; k++) {
            int i = l->alb_sorted[k];
            if (r->nalb < SEARCH_MAX_ALB && qry_match(&q, LS(l, l->albs[i].name), LS(l, l->albs[i].artist)) == pass) r->alb[r->nalb++] = i;
        }
        for (int k = 0; k < l->ntr; k++) {
            int i = l->by_title[k];
            const track_t *t = &l->tr[i];
            if (qry_match(&q, LS(l, t->title), LS(l, t->artist)) != pass) continue;
            r->ntrk_total++;
            if (r->ntrk < SEARCH_MAX_TRK) r->trk[r->ntrk++] = i;
        }
    }
}
