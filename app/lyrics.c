/* lyrics.c : analyseur LRC ([mm:ss.xx], [offset:], <mot>) avec repli sur texte brut. */
#include "lyrics.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

static int isws(int c) { return c == ' ' || c == '\t'; }

/* « [mm:ss]», «[mm:ss.x..xxx]» ou « : » avant la fraction ; open/close = '[' ']' ou '<' '>'. Renvoie la suite ou NULL. */
static const char *tm(const char *p, char open, char close, uint32_t *ms)
{
    if (*p != open) return NULL;
    p++;
    uint32_t min = 0, sec = 0, frac = 0;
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
    if (ms) *ms = (min * 60 + sec) * 1000 + frac;
    return p + 1;
}

/* « [offset:±ms] » : renvoie 1 et le decalage si la ligne en est une */
static int offset_tag(const char *p, long *off)
{
    if (*p != '[' || strncasecmp(p + 1, "offset:", 7)) return 0;
    char *e;
    long v = strtol(p + 8, &e, 10);
    if (e == p + 8 || *e != ']') return 0;
    *off = v > 3600000 ? 3600000 : v < -3600000 ? -3600000 : v;
    return 1;
}

/* en-tete « [lettres:...] » (ar, ti, al, by, length, re, ve, au...) */
static int header_tag(const char *p)
{
    if (*p != '[' || !isalpha((unsigned char)p[1])) return 0;
    p++;
    while (isalpha((unsigned char)*p)) p++;
    return *p == ':';
}

static char *trim(char *s)
{
    while (isws(*s)) s++;
    char *e = s + strlen(s);
    while (e > s && (isws(e[-1]) || e[-1] == '\r')) *--e = 0;
    return s;
}

/* retire les balises de mot <mm:ss.xx> */
static void strip_words(char *s)
{
    char *w = s;
    for (const char *r = s; *r;) {
        const char *q = tm(r, '<', '>', NULL);
        if (q) r = q; else *w++ = *r++;
    }
    *w = 0;
}

/* tri fusion stable sur t_ms (l'ordre d'origine departage) */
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
    /* une seule copie : fins de ligne \r\n, \r, \n -> NUL */
    size_t m = 0;
    for (size_t i = 0; i < len; i++) {
        char c = text[i];
        if (c == '\r') { if (i + 1 < len && text[i + 1] == '\n') i++; c = 0; }
        else if (c == '\n') c = 0;
        buf[m++] = c;
    }
    buf[m] = 0;

    /* passe 1 : balises horaires, decalage, lignes */
    long off = 0;
    int ntag = 0, nseg = 0;
    for (char *p = buf; p < buf + m; p += strlen(p) + 1) {
        const char *q = p;
        while (isws(*q)) q++;
        nseg++;
        if (offset_tag(q, &off)) continue;
        const char *e;
        while ((e = tm(q, '[', ']', NULL))) { ntag++; q = e; }
    }
    int synced = ntag >= 2;
    int cap = synced ? ntag : nseg;
    lyr_line_t *ln = cap ? malloc((size_t)cap * sizeof *ln) : NULL;
    if (!ln) { free(buf); return -1; }
    int n = 0, nonempty = 0;

    if (synced) {
        for (char *p = buf; p < buf + m; p += strlen(p) + 1) {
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
            for (s = q; k--; s = e) {
                uint32_t t;
                e = tm(s, '[', ']', &t);
                long v = (long)t - off;
                ln[n].t_ms = v < 0 ? 0 : (uint32_t)v;
                ln[n++].text = txt;
            }
        }
        if (nonempty && msort(ln, n) < 0) nonempty = 0;
    } else {
        for (char *p = buf; p < buf + m; p += strlen(p) + 1) {
            char *t = trim(p);
            if (header_tag(t)) continue;
            if (*t) nonempty++;
            else if (!nonempty) continue;   /* pas de blanc en tete */
            ln[n].t_ms = 0;
            ln[n++].text = t;
        }
        while (n > 0 && !*ln[n - 1].text) n--;   /* ni en queue */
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
    int lo = 0, hi = l->n;   /* premiere ligne avec t_ms > pos_ms */
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (l->lines[mid].t_ms <= pos_ms) lo = mid + 1; else hi = mid;
    }
    return lo - 1;
}
