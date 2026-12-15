/* lyrics.c: LRC parser ([mm:ss.xx], [offset:], <word>) with a fallback to plain text. */
#include "lyrics.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include "tagutil.h"
#include "ffdec.h"

static int isws(int c) { return c == ' ' || c == '\t'; }

/* "[mm:ss]", "[mm:ss.x..xxx]" or ":" before the fraction; open/close = '[' ']' or '<' '>'. Returns the rest or NULL.
   Computed in 64 bits; beyond UINT32_MAX ms (99999 min, for example), the time is saturated. */
static const char *tm(const char *p, char open, char close, uint32_t *ms)
{
    if (*p != open) return NULL;
    p++;
    uint64_t min = 0, sec = 0, frac = 0;
    int nd = 0;
    while (*p >= '0' && *p <= '9') { if (++nd > 5) return NULL; min = min * 10 + (uint32_t)(*p++ - '0'); }
    if (!nd || *p != ':') return NULL;
    p++;
    nd = 0;
    while (*p >= '0' && *p <= '9') { if (++nd > 2) return NULL; sec = sec * 10 + (uint32_t)(*p++ - '0'); }
    if (!nd) return NULL;
    if (*p == '.' || *p == ':') {
        p++;
        nd = 0;
        while (*p >= '0' && *p <= '9') { if (++nd > 3) return NULL; frac = frac * 10 + (uint32_t)(*p++ - '0'); }
        if (!nd) return NULL;
        if (nd == 1) frac *= 100; else if (nd == 2) frac *= 10;
    }
    if (*p != close) return NULL;
    if (ms) { uint64_t v = (min * 60 + sec) * 1000 + frac; *ms = v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }
    return p + 1;
}

/* "[offset:±ms]": returns 1 and the offset if the line is one */
static int offset_tag(const char *p, long *off)
{
    if (*p != '[' || strncasecmp(p + 1, "offset:", 7)) return 0;
    char *e;
    long v = strtol(p + 8, &e, 10);
    if (e == p + 8 || *e != ']') return 0;
    *off = v > 3600000 ? 3600000 : v < -3600000 ? -3600000 : v;
    return 1;
}

/* LRC header "[key:...]", known keys only (case ignored): "[Chorus: X]" stays text */
static int header_tag(const char *p)
{
    static const char *const key[] = { "ar", "ti", "al", "au", "by", "length", "re", "ve", "la", "id", "tool", "offset" };
    if (*p != '[') return 0;
    p++;
    size_t l = 0;
    while (isalpha((unsigned char)p[l])) l++;
    if (!l || p[l] != ':') return 0;
    for (size_t i = 0; i < sizeof key / sizeof *key; i++)
        if (strlen(key[i]) == l && !strncasecmp(p, key[i], l)) return 1;
    return 0;
}

static char *trim(char *s)
{
    while (isws(*s)) s++;
    char *e = s + strlen(s);
    while (e > s && (isws(e[-1]) || e[-1] == '\r')) *--e = 0;
    return s;
}

/* removes the word tags <mm:ss.xx> */
static void strip_words(char *s)
{
    char *w = s;
    for (const char *r = s; *r;) {
        const char *q = tm(r, '<', '>', NULL);
        if (q) r = q; else *w++ = *r++;
    }
    *w = 0;
}

/* stable merge sort on t_ms (the original order decides ties) */
static int msort(lyr_line_t *a, int n)
{
    lyr_line_t *t = malloc((size_t)n * sizeof *t);
    if (!t) return -1;
    lyr_line_t *src = a, *dst = t;
    for (int w = 1; w < n; w *= 2) {
        for (int lo = 0; lo < n; lo += 2 * w) {
            int mid = lo + w < n ? lo + w : n, hi = lo + 2 * w < n ? lo + 2 * w : n;
            int i = lo, j = mid, k = lo;
            while (i < mid && j < hi) dst[k++] = src[j].t_ms < src[i].t_ms ? src[j++] : src[i++];
            while (i < mid) dst[k++] = src[i++];
            while (j < hi) dst[k++] = src[j++];
        }
        lyr_line_t *s = src; src = dst; dst = s;
    }
    if (src != a) memcpy(a, src, (size_t)n * sizeof *a);
    free(t);
    return 0;
}

void lyr_free(lyr_t *l)
{
    if (!l) return;
    free(l->lines);
    free(l->buf);
    memset(l, 0, sizeof *l);
}

int lyr_parse(const char *text, size_t len, lyr_t *out)
{
    memset(out, 0, sizeof *out);
    if (!text) return -1;
    if (len > LYR_MAX - 1) len = LYR_MAX - 1;
    len = strnlen(text, len);
    if (len >= 3 && !memcmp(text, "\xEF\xBB\xBF", 3)) { text += 3; len -= 3; }

    char *buf = malloc(len + 1);
    if (!buf) return -1;
    /* a single copy: line ends \r\n, \r, \n -> NUL */
    size_t m = 0;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\r') { if (i + 1 < len && text[i + 1] == '\n') i++; c = 0; }
        else if (c == '\n') c = 0;
        buf[m++] = c;
    }
    buf[m] = 0;

    /* pass 1: time tags, lines that carry some, offset, lines */
    long off = 0;
    int ntag = 0, ntl = 0, nseg = 0;
    for (char *p = buf; p < buf + m; p += strlen(p) + 1) {
        const char *q = p;
        while (isws(*q)) q++;
        nseg++;
        if (offset_tag(q, &off)) continue;
        const char *e;
        int k = 0;
        while ((e = tm(q, '[', ']', NULL))) { k++; q = e; }
        ntag += k;
        if (k) ntl++;
    }
    int synced = ntl >= 2;   /* at least 2 LINES with a time tag */
    int cap = synced ? ntag : nseg < LYR_MAX_LINES ? nseg : LYR_MAX_LINES;
    lyr_line_t *ln = cap ? malloc((size_t)cap * sizeof *ln) : NULL;
    if (!ln) { free(buf); return -1; }
    int n = 0, nonempty = 0;

    /* pass 2: trim() and strip_words() write NULs into the line; so the next one is computed before */
    if (synced) {
        for (char *p = buf, *nx; p < buf + m && n < cap; p = nx) {
            nx = p + strlen(p) + 1;
            const char *q = p;
            long dummy;
            while (isws(*q)) q++;
            if (offset_tag(q, &dummy)) continue;
            const char *s = q, *e;
            int k = 0;
            while ((e = tm(s, '[', ']', NULL))) { k++; s = e; }
            if (!k) continue;
            char *txt = (char *)s;
            strip_words(txt);
            txt = trim(txt);
            if (*txt) nonempty++;
            for (s = q; k-- && n < cap; s = e) {
                uint32_t t;
                e = tm(s, '[', ']', &t);
                int64_t v = (int64_t)t - off;
                ln[n].t_ms = v < 0 ? 0 : v > UINT32_MAX ? UINT32_MAX : (uint32_t)v;
                ln[n++].text = txt;
            }
        }
        if (nonempty && msort(ln, n) < 0) nonempty = 0;
        if (nonempty && n > LYR_MAX_LINES) {   /* the first ones by time */
            n = LYR_MAX_LINES;
            nonempty = 0;
            for (int i = 0; i < n && !nonempty; i++) nonempty = *ln[i].text != 0;
            lyr_line_t *r = realloc(ln, (size_t)n * sizeof *ln);
            if (r) ln = r;
        }
    } else {
        /* cap <= LYR_MAX_LINES: the first lines of the file */
        for (char *p = buf, *nx; p < buf + m && n < cap; p = nx) {
            nx = p + strlen(p) + 1;
            char *t = trim(p);
            if (header_tag(t)) continue;
            if (*t) nonempty++;
            else if (!nonempty) continue;   /* no blank at the start */
            ln[n].t_ms = 0;
            ln[n++].text = t;
        }
        while (n > 0 && !*ln[n - 1].text) n--;   /* nor at the end */
    }
    if (!nonempty || !n) { free(ln); free(buf); return -1; }
    out->synced = synced;
    out->n = n;
    out->lines = ln;
    out->buf = buf;
    return 0;
}

int lyr_line_at(const lyr_t *l, uint32_t pos_ms)
{
    if (!l || !l->synced || l->n <= 0) return -1;
    int lo = 0, hi = l->n;   /* first line with t_ms > pos_ms */
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (l->lines[mid].t_ms <= pos_ms) lo = mid + 1; else hi = mid;
    }
    return lo - 1;
}

/* ------------------------------------------------------------------ reading the tags */
/* USLT (v2.3/v2.4) or ULT (v2.2) of the ID3v2 tag placed at base: first non-empty frame. Every size is bounded by the tag and the file. */
static int id3_uslt(int fd, off_t base, char *out, size_t n)
{
    uint8_t h[10];
    struct stat st;
    out[0] = 0;
    if (fstat(fd, &st) || tu_pread_all(fd, h, 10, base) || memcmp(h, "ID3", 3)) return 0;
    int ver = h[3];
    if (ver < 2 || ver > 4) return 0;
    int64_t pos = (int64_t)base + 10, end = pos + tu_synchsafe(h + 6);
    if (end > st.st_size) end = st.st_size;
    if (ver >= 3 && (h[5] & 0x40)) {   /* extended header */
        uint8_t e[4];
        if (tu_pread_all(fd, e, 4, pos)) return 0;
        pos += ver == 4 ? tu_synchsafe(e) : (int64_t)tu_be32(e) + 4;
    }
    int hl = ver == 2 ? 6 : 10;
    for (int g = 0; g < 4096 && pos + hl <= end; g++) {
        uint8_t fh[10];
        if (tu_pread_all(fd, fh, hl, pos) || !fh[0]) break;
        int64_t sz = ver == 2 ? ((int64_t)fh[3] << 16 | fh[4] << 8 | fh[5]) : ver == 4 ? (int64_t)tu_synchsafe(fh + 4) : (int64_t)tu_be32(fh + 4);
        int64_t d = pos + hl;
        if (sz == 0 || sz > end - d) break;
        pos = d + sz;
        if (memcmp(fh, ver == 2 ? "ULT" : "USLT", ver == 2 ? 3 : 4)) continue;
        int fl = ver == 2 ? 0 : fh[9], unsync = 0;
        if (ver == 3 && (fl & 0xC0)) continue;                    /* compressed / encrypted */
        if (ver == 4 && (fl & 0x0C)) continue;
        if (ver == 3 && (fl & 0x20)) { d += 1; sz -= 1; }         /* group identifier */
        if (ver == 4) { int ex = ((fl & 0x40) ? 1 : 0) + ((fl & 1) ? 4 : 0); d += ex; sz -= ex; unsync = fl & 2; }
        if (sz < 5) continue;
        size_t cap = 2 * n + 1024, rl = (size_t)sz < cap ? (size_t)sz : cap;   /* enough for n bytes of UTF-8 output, whatever the encoding */
        uint8_t *b = malloc(rl);
        if (!b) return 0;
        int r = 0;
        if (tu_pread_all(fd, b, rl, d) == 0) {
            if (unsync) { size_t w = 0; for (size_t i = 0; i < rl; i++) { b[w++] = b[i]; if (b[i] == 0xFF && i + 1 < rl && !b[i + 1]) i++; } rl = w; }
            int enc = b[0];
            size_t p = 4;   /* encoding byte + language, then the descriptor */
            if (enc <= 3 && rl > p) {
                if (enc == 0 || enc == 3) { while (p < rl && b[p]) p++; if (p < rl) p++; else p = 0; }
                else { while (p + 1 < rl && (b[p] || b[p + 1])) p += 2; if (p + 1 < rl) p += 2; else p = 0; }
                if (p) { b[p - 1] = (uint8_t)enc; tu_id3_text(b + p - 1, rl - (p - 1), out, n); r = (int)strlen(out); }
            }
        }
        free(b);
        if (r > 0) return r;
        out[0] = 0;
    }
    return 0;
}

/* VORBIS_COMMENT block: LYRICS, otherwise UNSYNCEDLYRICS (key case ignored) */
static int vc_lyrics(const uint8_t *b, uint32_t len, char *out, size_t n)
{
    if (len < 8) return 0;
    uint64_t p = 4 + (uint64_t)tu_le32(b);
    if (p + 4 > len) return 0;
    uint32_t cnt = tu_le32(b + p);
    p += 4;
    const uint8_t *best = NULL;
    size_t bl = 0;
    int bp = 0;
    for (uint32_t i = 0; i < cnt && p + 4 <= len; i++) {
        uint32_t l = tu_le32(b + p);
        p += 4;
        if (l > len - p) break;
        const uint8_t *e = memchr(b + p, '=', l);
        if (e) {
            size_t kl = (size_t)(e - (b + p)), vl = l - kl - 1;
            int pr = kl == 6 && !strncasecmp((const char *)b + p, "LYRICS", 6) ? 2
                   : kl == 14 && !strncasecmp((const char *)b + p, "UNSYNCEDLYRICS", 14) ? 1 : 0;
            if (pr > bp && vl) { best = e + 1; bl = vl; bp = pr; }
        }
        p += l;
    }
    if (!best) return 0;
    size_t k = bl < n - 1 ? bl : n - 1;
    memcpy(out, best, k);
    out[k] = 0;
    return (int)k;
}

static int flac_lyrics(int fd, off_t pos, char *out, size_t n)
{
    uint8_t h[4];
    if (tu_pread_all(fd, h, 4, pos) || memcmp(h, "fLaC", 4)) return 0;
    pos += 4;
    for (int guard = 0; guard < 256; guard++) {
        if (tu_pread_all(fd, h, 4, pos)) break;
        int last = h[0] >> 7, type = h[0] & 0x7f;
        uint32_t len = ((uint32_t)h[1] << 16) | (h[2] << 8) | h[3];
        pos += 4;
        if (type == 4) {
            int r = 0;
            uint8_t *b = len > 8 && len <= (1u << 20) ? malloc(len) : NULL;
            if (b && tu_pread_all(fd, b, len, pos) == 0) r = vc_lyrics(b, len, out, n);
            free(b);
            return r;
        }
        pos += len;
        if (last) break;
    }
    return 0;
}

static int wav_lyrics(int fd, char *out, size_t n)
{
    struct stat st;
    uint8_t ch[8];
    if (fstat(fd, &st)) return 0;
    int64_t pos = 12;
    for (int guard = 0; guard < 256 && pos + 8 <= st.st_size; guard++) {
        if (tu_pread_all(fd, ch, 8, pos)) break;
        uint32_t sz = tu_le32(ch + 4);
        if (!memcmp(ch, "id3 ", 4) || !memcmp(ch, "ID3 ", 4)) return id3_uslt(fd, (off_t)(pos + 8), out, n);
        pos += 8 + (int64_t)sz + (sz & 1);
    }
    return 0;
}

int lyr_read_tag(const char *path, char *out, size_t n)
{
    uint8_t h[12], m[4];
    int r = 0;
    if (!out || !n) return 0;
    out[0] = 0;
    if (!path || n < 2) return 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return 0;
    if (tu_pread_all(fd, h, 12, 0)) { close(fd); return 0; }
    if (!memcmp(h, "ID3", 3)) {
        off_t end = 10 + (off_t)tu_synchsafe(h + 6) + ((h[5] & 0x10) ? 10 : 0);
        if (tu_pread_all(fd, m, 4, end) == 0 && !memcmp(m, "fLaC", 4)) r = flac_lyrics(fd, end, out, n);
        else r = id3_uslt(fd, 0, out, n);
    } else if (!memcmp(h, "fLaC", 4)) r = flac_lyrics(fd, 0, out, n);
    else if (!memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) r = wav_lyrics(fd, out, n);
    /* MPEG audio frame at the start (layer != 00, otherwise ADTS): MP3 without ID3v2, so without USLT; this FFmpeg has no MP3 demuxer and would probe in vain */
    else if (h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && (h[1] & 0x06)) r = 0;
    else {
        close(fd);
        r = ffd_lyrics(path, out, n);
        if (r < 0) r = 0;
        if ((size_t)r > n - 1) r = (int)(n - 1);
        out[r] = 0;
        return r;
    }
    close(fd);
    return r;
}

int lyr_load(const char *path, lyr_t *out)
{
    memset(out, 0, sizeof *out);
    char *buf = malloc(LYR_MAX);   /* on the heap: the interface thread has a small stack */
    if (!buf) return -1;
    int r = lyr_read_tag(path, buf, LYR_MAX), rc = -1;
    if (r > 0) rc = lyr_parse(buf, (size_t)r, out);
    free(buf);
    return rc;
}
