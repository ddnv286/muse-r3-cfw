/* dlna.c : serveurs de musique DLNA / UPnP. Voir dlna.h.
 *  - decouverte : M-SEARCH SSDP (UDP multicast 239.255.255.250:1900), puis description XML de chaque serveur (nom, adresse du
 *    service ContentDirectory) ;
 *  - parcours : SOAP « Browse » (BrowseDirectChildren) ; la reponse porte un document DIDL-Lite protege par des entites ;
 *  - titres : seulement FLAC et MP3 (les deux formats que netfile.c sait lire en continu) ; les autres sont comptes, pas montres.
 * Le reseau vit dans un fil ; les pages appartiennent au fil de l'interface. */
#define _GNU_SOURCE
#include "dlna.h"
#include "web.h"
#include "i18n.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define DOC_MAX (640 * 1024)
#define NPAGES 5
#define TRIES 2

typedef struct { char name[64], sub[64], base[64], ctl[160]; } srv_t;

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int worker_started;

/* ------------------------------------------------------------------ XML minimal */
static void unesc(char *s)                              /* entites XML, sur place */
{
    char *w = s;
    for (const char *r = s; *r;) {
        if (*r != '&') { *w++ = *r++; continue; }
        if (!strncmp(r, "&amp;", 5)) { *w++ = '&'; r += 5; }
        else if (!strncmp(r, "&lt;", 4)) { *w++ = '<'; r += 4; }
        else if (!strncmp(r, "&gt;", 4)) { *w++ = '>'; r += 4; }
        else if (!strncmp(r, "&quot;", 6)) { *w++ = '"'; r += 6; }
        else if (!strncmp(r, "&apos;", 6)) { *w++ = '\''; r += 6; }
        else if (r[1] == '#') {
            char *e;
            unsigned long c = r[2] == 'x' || r[2] == 'X' ? strtoul(r + 3, &e, 16) : strtoul(r + 2, &e, 10);
            if (*e != ';' || !c || c > 0x10FFFF) { *w++ = *r++; continue; }
            if (c < 0x80) *w++ = (char)c;
            else if (c < 0x800) { *w++ = (char)(0xC0 | c >> 6); *w++ = (char)(0x80 | (c & 63)); }
            else if (c < 0x10000) { *w++ = (char)(0xE0 | c >> 12); *w++ = (char)(0x80 | (c >> 6 & 63)); *w++ = (char)(0x80 | (c & 63)); }
            else { *w++ = (char)(0xF0 | c >> 18); *w++ = (char)(0x80 | (c >> 12 & 63)); *w++ = (char)(0x80 | (c >> 6 & 63)); *w++ = (char)(0x80 | (c & 63)); }
            r = e + 1;
        } else *w++ = *r++;
    }
    *w = 0;
}
/* premiere balise <tag ...>contenu</tag> dans [s, end) : debut du contenu, sa longueur et la balise ouvrante ; NULL si absente */
static const char *xml_find(const char *s, const char *end, const char *tag, const char **open, size_t *clen)
{
    char nd[48], cl[52];
    snprintf(nd, sizeof nd, "<%s", tag);
    snprintf(cl, sizeof cl, "</%s>", tag);
    size_t tl = strlen(nd);
    for (const char *p = s; p && p < end; p++) {
        p = strstr(p, nd);
        if (!p || p >= end) return NULL;
        char c = p[tl];
        if (c != ' ' && c != '>' && c != '/' && c != '\t' && c != '\r' && c != '\n') continue;
        const char *gt = strchr(p, '>');
        if (!gt || gt >= end) return NULL;
        if (open) *open = p;
        if (gt[-1] == '/') { *clen = 0; return gt + 1; }
        const char *e = strstr(gt + 1, cl);
        if (!e || e > end) return NULL;
        *clen = (size_t)(e - gt - 1);
        return gt + 1;
    }
    return NULL;
}
static int xml_text(const char *s, const char *end, const char *tag, char *out, size_t n)
{
    size_t l;
    const char *c = xml_find(s, end, tag, NULL, &l);
    out[0] = 0;
    if (!c) return 0;
    if (l >= n) l = n - 1;
    memcpy(out, c, l);
    out[l] = 0;
    unesc(out);
    char *t = out;
    while (*t == ' ' || *t == '\n' || *t == '\r' || *t == '\t') t++;
    memmove(out, t, strlen(t) + 1);
    for (size_t k = strlen(out); k && (out[k - 1] == ' ' || out[k - 1] == '\n' || out[k - 1] == '\r' || out[k - 1] == '\t'); k--) out[k - 1] = 0;
    return out[0] != 0;
}
static int xml_attr(const char *open, const char *name, char *out, size_t n)
{
    out[0] = 0;
    const char *gt = strchr(open, '>');
    size_t nl = strlen(name);
    if (!gt) return 0;
    for (const char *p = open; (p = strstr(p, name)) && p < gt; p++) {
        if (p == open || (p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n' && p[-1] != '\r') || p[nl] != '=') continue;
        char q = p[nl + 1];
        if (q != '"' && q != '\'') continue;
        const char *v = p + nl + 2, *e = strchr(v, q);
        if (!e || e > gt) return 0;
        size_t l = (size_t)(e - v);
        if (l >= n) l = n - 1;
        memcpy(out, v, l);
        out[l] = 0;
        unesc(out);
        return 1;
    }
    return 0;
}
static void xml_escape(char *o, size_t n, const char *s)
{
    size_t k = 0;
    for (; *s && k + 7 < n; s++) {
        const char *r = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : *s == '"' ? "&quot;" : NULL;
        if (r) { size_t l = strlen(r); memcpy(o + k, r, l); k += l; }
        else o[k++] = *s;
    }
    o[k] = 0;
}
static int wifi_down(void)
{
    char b[16] = "";
    FILE *f = fopen("/sys/class/net/wlan0/operstate", "r");
    if (!f) return 0;
    if (!fgets(b, sizeof b, f)) b[0] = 0;
    fclose(f);
    return !strncmp(b, "down", 4);
}

/* ------------------------------------------------------------------ serveurs */
static srv_t srv[DL_MAXSRV];                           /* fil de l'interface seulement (copie faite par dn_poll) */
static int nsrv;
static srv_t pend_srv[DL_MAXSRV];                      /* mx */
static int pend_n, pend_ready;
static int want_scan, scanning;
static webcancel_t cancel = {0, -1};

static int ssdp_collect(char loc[][200], int max)
{
    int n = 0;
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return 0;
    unsigned char ttl = 2;
    setsockopt(s, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(1900)};
    a.sin_addr.s_addr = inet_addr("239.255.255.250");
    static const char req[] = "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                              "ST: urn:schemas-upnp-org:device:MediaServer:1\r\nUSER-AGENT: " WEB_UA " UPnP/1.0\r\n\r\n";
    struct timespec t0;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    int sent = 0;
    for (;;) {
        struct timespec t;
        clock_gettime(CLOCK_MONOTONIC, &t);
        long ms = (t.tv_sec - t0.tv_sec) * 1000 + (t.tv_nsec - t0.tv_nsec) / 1000000;
        if (ms > 4000 || n >= max) break;
        if ((sent == 0 && ms >= 0) || (sent == 1 && ms >= 700)) { sendto(s, req, sizeof req - 1, 0, (struct sockaddr *)&a, sizeof a); sent++; }
        struct pollfd pf = {s, POLLIN, 0};
        if (poll(&pf, 1, 200) != 1) continue;
        char b[1500];
        ssize_t r = recv(s, b, sizeof b - 1, 0);
        if (r <= 0) continue;
        b[r] = 0;
        const char *l = strcasestr(b, "\nLOCATION:");
        if (!l) continue;
        l += 10;
        while (*l == ' ') l++;
        size_t k = strcspn(l, "\r\n");
        if (k < 12 || k >= 200 || strncasecmp(l, "http://", 7)) continue;
        char u[200];
        snprintf(u, sizeof u, "%.*s", (int)k, l);
        int dup = 0;
        for (int i = 0; i < n; i++) if (!strcmp(loc[i], u)) dup = 1;
        if (!dup) memcpy(loc[n++], u, sizeof u);
    }
    close(s);
    return n;
}
/* description d'un serveur : nom et adresse de ContentDirectory ; 0 si c'est un serveur de musique utilisable */
static int describe(const char *location, srv_t *o)
{
    size_t len = 0;
    char *doc = (char *)web_get(location, 96 * 1024, &len, &cancel);
    if (!doc) return -1;
    const char *end = doc + len, *open;
    size_t l;
    char host[64] = "", model[48] = "", maker[48] = "";
    const char *h = location + 7;
    snprintf(host, sizeof host, "%.*s", (int)strcspn(h, "/"), h);
    snprintf(o->base, sizeof o->base, "http://%s", host);
    xml_text(doc, end, "friendlyName", o->name, sizeof o->name);
    xml_text(doc, end, "modelName", model, sizeof model);
    xml_text(doc, end, "manufacturer", maker, sizeof maker);
    int ok = 0;
    const char *cd = strstr(doc, ":ContentDirectory:");
    if (cd) {
        const char *c = xml_find(cd, end, "controlURL", &open, &l);
        if (c && l && l < sizeof o->ctl) { snprintf(o->ctl, sizeof o->ctl, "%.*s", (int)l, c); unesc(o->ctl); ok = 1; }
    }
    if (ok && !strncasecmp(o->ctl, "http://", 7)) {            /* adresse absolue : on garde son hote */
        char tmp[sizeof o->ctl];
        snprintf(tmp, sizeof tmp, "%s", o->ctl + 7);
        size_t k = strcspn(tmp, "/");
        snprintf(o->base, sizeof o->base, "http://%.*s", (int)k, tmp);
        memmove(o->ctl, tmp + k, strlen(tmp + k) + 1);
    }
    if (ok && o->ctl[0] != '/') { memmove(o->ctl + 1, o->ctl, strlen(o->ctl) + 1); o->ctl[0] = '/'; }
    if (!o->name[0]) snprintf(o->name, sizeof o->name, "%s", host);
    snprintf(o->sub, sizeof o->sub, "%s%s%s", model[0] ? model : maker, model[0] || maker[0] ? " · " : "", host);
    free(doc);
    return ok ? 0 : -1;
}
static int by_name(const void *a, const void *b) { return strcasecmp(((const srv_t *)a)->name, ((const srv_t *)b)->name); }
static void do_scan(void)
{
    static char loc[DL_MAXSRV + 4][200];
    int n = ssdp_collect(loc, DL_MAXSRV + 4);
    srv_t found[DL_MAXSRV];
    int k = 0;
    for (int i = 0; i < n && k < DL_MAXSRV; i++) {
        memset(&found[k], 0, sizeof found[k]);
        if (describe(loc[i], &found[k]) == 0) {
            int dup = 0;
            for (int j = 0; j < k; j++) if (!strcmp(found[j].base, found[k].base) && !strcmp(found[j].ctl, found[k].ctl)) dup = 1;
            if (!dup) k++;
        }
    }
    qsort(found, (size_t)k, sizeof found[0], by_name);
    pthread_mutex_lock(&mx);
    memcpy(pend_srv, found, sizeof found[0] * (size_t)k);
    pend_n = k;
    pend_ready = 1;
    scanning = 0;
    pthread_mutex_unlock(&mx);
    L("dlna : %d serveur(s) trouve(s) sur %d reponse(s)", k, n);
}

/* ------------------------------------------------------------------ parcours d'un dossier */
typedef struct { int srv; char oid[DL_OID]; int offset; } job_t;
typedef struct { job_t j; int state, n, nt, nskip, more, raw; dlrow_t *row; lib_t *lib; } result_t;
typedef struct { char path[300], title[128], artist[96], album[96], cover[128]; } tstr_t;

static job_t job;
static int job_pending, job_active;
static unsigned gen;
static result_t done;
static int done_ready;

static uint32_t parse_dur(const char *s)                 /* « 0:04:12.000 » */
{
    unsigned h = 0, m = 0;
    double sec = 0;
    if (sscanf(s, "%u:%u:%lf", &h, &m, &sec) < 3) return 0;
    return (uint32_t)(((h * 60 + m) * 60) * 1000 + (unsigned)(sec * 1000));
}
/* Format d'un fichier d'apres son type MIME, sinon son extension : 'f' FLAC, 'm' MP3, 'o' autre format lu par FFmpeg (WAV, AAC/M4A, ALAC,
 * OGG, Opus, WMA, AIFF), 0 : pas lisible (video, liste de lecture, PCM brut, DSD...) */
static int kind_of(const char *mime, const char *url)
{
    if (!strncasecmp(mime, "video/", 6) || strcasestr(mime, "mpegurl") || strcasestr(mime, "x-scpls") || strcasestr(mime, "dsd") || strcasestr(mime, "audio/l16")) return 0;
    if (strcasestr(mime, "flac")) return 'f';
    if (strcasestr(mime, "mpeg") || strcasestr(mime, "mp3")) return 'm';
    static const char *const mimes[] = {"wav", "wave", "mp4", "m4a", "aac", "ogg", "vorbis", "opus", "wma", "aiff", "alac", "x-ape", "x-monkeys"};
    for (unsigned i = 0; i < sizeof mimes / sizeof mimes[0]; i++) if (strcasestr(mime, mimes[i])) return 'o';
    const char *q = url + strcspn(url, "?#"), *e = q;
    while (e > url && e[-1] != '.' && e[-1] != '/') e--;
    if (e > url && e[-1] == '.') {
        static const char *const exts[] = {"wav", "m4a", "mp4", "aac", "ogg", "oga", "opus", "wma", "aif", "aiff", "ape"};
        size_t l = (size_t)(q - e);
        if (l == 4 && !strncasecmp(e, "flac", 4)) return 'f';
        if (l == 3 && !strncasecmp(e, "mp3", 3)) return 'm';
        for (unsigned i = 0; i < sizeof exts / sizeof exts[0]; i++) if (strlen(exts[i]) == l && !strncasecmp(e, exts[i], l)) return 'o';
    }
    return 0;
}
/* Choisit le fichier d'un titre parmi ses « res » : FLAC, puis un autre format sans perte ou d'origine, puis MP3. Renvoie 'f', 'm', 'o' ou 0 */
static int pick_res(const char *body, const char *end, char *url, size_t un, uint32_t *dur)
{
    int best = 0, bestrank = 0;
    for (const char *p = body; p < end;) {
        const char *open;
        size_t l;
        const char *c = xml_find(p, end, "res", &open, &l);
        if (!c) break;
        p = c + l;
        char pi[200], mime[64] = "", u[300];
        if (!xml_attr(open, "protocolInfo", pi, sizeof pi) || strncasecmp(pi, "http-get:", 9) || l >= sizeof u || l < 12) continue;
        const char *m = strchr(pi + 9, ':');                  /* http-get:*:audio/flac:... */
        if (m) { m = strchr(m + 1, ':') ? m + 1 : NULL; }
        if (m) snprintf(mime, sizeof mime, "%.*s", (int)strcspn(m, ":"), m);
        memcpy(u, c, l);
        u[l] = 0;
        unesc(u);
        int kind = kind_of(mime, u);
        int rank = kind == 'f' ? 3 : kind == 'o' ? 2 : kind == 'm' ? 1 : 0;
        if (rank <= bestrank) continue;
        if (strncasecmp(u, "http://", 7) || strlen(u) + 6 > un) continue;
        snprintf(url, un, "%s", u);
        char d[24];
        *dur = xml_attr(open, "duration", d, sizeof d) ? parse_dur(d) : 0;
        best = kind;
        bestrank = rank;
    }
    return best;
}
static int parse_didl(const char *didl, const job_t *j, result_t *r, int *total_seen)
{
    (void)j;
    tstr_t *ts = malloc(sizeof *ts * DL_BATCH);
    otrack_t *ot = malloc(sizeof *ot * DL_BATCH);
    r->row = calloc(DL_BATCH, sizeof *r->row);
    if (!ts || !ot || !r->row) { free(ts); free(ot); free(r->row); r->row = NULL; return -1; }
    const char *end = didl + strlen(didl);
    for (const char *p = didl; p < end;) {
        const char *c = strstr(p, "<container"), *i = strstr(p, "<item");
        int is_item = i && (!c || i < c);
        const char *at = is_item ? i : c;
        if (!at) break;
        const char *tag = is_item ? "item" : "container";
        const char *open;
        size_t l;
        const char *body = xml_find(at, end, tag, &open, &l);
        if (!body) break;
        const char *be = body + l;
        p = be;
        (*total_seen)++;
        if (r->n >= DL_BATCH) continue;
        char oid[DL_OID], title[128], cls[64] = "";
        if (!xml_attr(open, "id", oid, sizeof oid) || !oid[0]) continue;
        xml_text(body, be, "dc:title", title, sizeof title);
        xml_text(body, be, "upnp:class", cls, sizeof cls);
        if (!title[0]) snprintf(title, sizeof title, tr("(sans nom)"));
        dlrow_t *row = &r->row[r->n];
        memset(row, 0, sizeof *row);
        if (!is_item) {
            char cc[16];
            row->ti = -1;
            snprintf(row->name, sizeof row->name, "%s", title);
            snprintf(row->oid, sizeof row->oid, "%s", oid);
            if (xml_attr(open, "childCount", cc, sizeof cc) && atoi(cc) > 0) snprintf(row->sub, sizeof row->sub, "%s", trc(atoi(cc), "%d élément", "%d éléments"));
            char art[160];
            if (xml_text(body, be, "upnp:albumArtURI", art, sizeof art) && strlen(art) < sizeof row->img && !strncasecmp(art, "http://", 7))
                snprintf(row->img, sizeof row->img, "%s", art);
            r->n++;
            continue;
        }
        if (strncmp(cls, "object.item.audioItem", 21)) continue;          /* images, videos... */
        char url[300];
        uint32_t dur = 0;
        int kind = pick_res(body, be, url, sizeof url, &dur);
        if (!kind) { r->nskip++; continue; }                               /* format que le R3 ne lit pas en continu */
        tstr_t *s = &ts[r->nt];
        otrack_t *t = &ot[r->nt];
        memset(s, 0, sizeof *s);
        memset(t, 0, sizeof *t);
        snprintf(s->path, sizeof s->path, "dl:%c:%s", kind, url);
        snprintf(s->title, sizeof s->title, "%s", title);
        if (!xml_text(body, be, "upnp:artist", s->artist, sizeof s->artist)) xml_text(body, be, "dc:creator", s->artist, sizeof s->artist);
        xml_text(body, be, "upnp:album", s->album, sizeof s->album);
        char tn[16], art[160];
        if (xml_text(body, be, "upnp:originalTrackNumber", tn, sizeof tn)) t->trackno = atoi(tn);
        if (xml_text(body, be, "upnp:albumArtURI", art, sizeof art) && strlen(art) < sizeof s->cover && !strncasecmp(art, "http://", 7))
            snprintf(s->cover, sizeof s->cover, "%s", art);
        t->path = s->path; t->title = s->title; t->artist = s->artist; t->album = s->album; t->cover = s->cover; t->page = "";
        t->dur_ms = dur;
        row->ti = r->nt;
        snprintf(row->name, sizeof row->name, "%s", title);
        snprintf(row->oid, sizeof row->oid, "%s", oid);
        r->nt++;
        r->n++;
    }
    r->lib = r->nt ? lib_online(ot, r->nt) : NULL;
    if (r->nt && !r->lib) r->n = r->n - r->nt;                              /* memoire : plus de titres (les dossiers restent) */
    free(ts); free(ot);
    return 0;
}
static int browse(const job_t *j, const srv_t *sv, result_t *r)
{
    char url[256], oid[2 * DL_OID + 16], body[1200];
    snprintf(url, sizeof url, "%s%s", sv->base, sv->ctl);
    xml_escape(oid, sizeof oid, j->oid);
    snprintf(body, sizeof body,
             "<?xml version=\"1.0\"?><s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
             "<s:Body><u:Browse xmlns:u=\"urn:schemas-upnp-org:service:ContentDirectory:1\"><ObjectID>%s</ObjectID>"
             "<BrowseFlag>BrowseDirectChildren</BrowseFlag><Filter>dc:title,dc:creator,upnp:artist,upnp:album,upnp:albumArtURI,upnp:originalTrackNumber,res,res@duration</Filter>"
             "<StartingIndex>%d</StartingIndex><RequestedCount>%d</RequestedCount><SortCriteria></SortCriteria></u:Browse></s:Body></s:Envelope>",
             oid, j->offset, DL_BATCH);
    size_t len = 0;
    char *doc = (char *)web_post(url, "urn:schemas-upnp-org:service:ContentDirectory:1#Browse", body, DOC_MAX, &len, &cancel);
    if (!doc) return -1;
    const char *end = doc + len;
    size_t l;
    const char *res = xml_find(doc, end, "Result", NULL, &l);
    if (!res) { free(doc); return -1; }
    char tot[16] = "", num[16] = "";
    xml_text(doc, end, "TotalMatches", tot, sizeof tot);
    xml_text(doc, end, "NumberReturned", num, sizeof num);
    char *didl = malloc(l + 1);
    if (!didl) { free(doc); return -1; }
    memcpy(didl, res, l);
    didl[l] = 0;
    free(doc);
    unesc(didl);
    int seen = 0;
    int rc = parse_didl(didl, j, r, &seen);
    free(didl);
    if (rc) return -1;
    int got = num[0] ? atoi(num) : seen;
    if (got > DL_BATCH) got = DL_BATCH;
    r->raw = seen < got ? seen : got;
    int total = tot[0] ? atoi(tot) : 0;
    r->more = r->raw > 0 && j->offset + r->raw < total && j->offset + r->raw < DL_MAX && seen >= DL_BATCH;
    return 0;
}
static void result_free(result_t *r)
{
    if (r->lib) lib_unref(r->lib);
    free(r->row);
    memset(r, 0, sizeof *r);
}
static void *worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mx);
    for (;;) {
        while (!want_scan && !job_pending) pthread_cond_wait(&cv, &mx);
        if (want_scan) {
            want_scan = 0;
            scanning = 1;
            cancel.stop = 0;
            pthread_mutex_unlock(&mx);
            do_scan();
            pthread_mutex_lock(&mx);
            scanning = 0;
            continue;
        }
        job_t j = job;
        srv_t sv;
        memset(&sv, 0, sizeof sv);
        if (j.srv >= 0 && j.srv < nsrv) sv = srv[j.srv];
        unsigned g = gen;
        job_pending = 0;
        job_active = 1;
        cancel.stop = 0;
        result_t r;
        memset(&r, 0, sizeof r);
        r.j = j;
        r.state = DS_ERR;
        for (int t = 0; t < TRIES && g == gen && sv.ctl[0]; t++) {
            pthread_mutex_unlock(&mx);
            result_free(&r);
            r.j = j;
            int rc = browse(&j, &sv, &r);
            int last_st = web_last_status();
            if (rc && g == gen) L("dlna : essai %d manque", t + 1);
            pthread_mutex_lock(&mx);
            if (rc == 0) { r.state = DS_OK; break; }
            if (last_st == 401 || last_st == 403) { result_free(&r); r.j = j; r.state = DS_DENIED; break; }
            result_free(&r);
            r.j = j;
            if (wifi_down()) { r.state = DS_OFFLINE; break; }
        }
        job_active = 0;
        if (g != gen) { result_free(&r); continue; }
        if (done_ready) result_free(&done);
        done = r;
        done_ready = 1;
        L("dlna : dossier : %s, %d ligne(s), %d titre(s), %d ignore(s)", r.state == DS_OK ? "recu" : "sans reponse", r.n, r.nt, r.nskip);
    }
    return NULL;
}
static void spawn_worker(void)                              /* mx tenu */
{
    if (worker_started) return;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    worker_started = pthread_create(&t, &at, worker, NULL) == 0;
    pthread_attr_destroy(&at);
}

/* ------------------------------------------------------------------ interface : serveurs */
void dn_scan(void)
{
    pthread_mutex_lock(&mx);
    spawn_worker();
    if (!scanning && !want_scan) { want_scan = worker_started; pthread_cond_signal(&cv); }
    pthread_mutex_unlock(&mx);
}
int dn_scanning(void)
{
    pthread_mutex_lock(&mx);
    int r = scanning || want_scan;
    pthread_mutex_unlock(&mx);
    return r;
}
int dn_nsrv(void) { return nsrv; }
const char *dn_srv_name(int i) { return i >= 0 && i < nsrv ? srv[i].name : ""; }
const char *dn_srv_sub(int i) { return i >= 0 && i < nsrv ? srv[i].sub : ""; }

/* ------------------------------------------------------------------ interface : pages */
static dpage_t pages[NPAGES];
static unsigned clock_used;

static int same(const dpage_t *p, int srv_i, const char *oid) { return p->state && p->srv == srv_i && !strcmp(p->oid, oid); }
static void page_clear(dpage_t *p)
{
    if (p->lib) lib_unref(p->lib);
    free(p->idx);
    free(p->row);
    memset(p, 0, sizeof *p);
}
static void request(const dpage_t *p, int offset)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    job.srv = p->srv; job.offset = offset;
    snprintf(job.oid, sizeof job.oid, "%s", p->oid);
    spawn_worker();
    job_pending = worker_started;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
}
static int in_progress(const dpage_t *p)
{
    pthread_mutex_lock(&mx);
    int r = (job_pending || job_active) && job.srv == p->srv && !strcmp(job.oid, p->oid);
    if (done_ready && done.j.srv == p->srv && !strcmp(done.j.oid, p->oid)) r = 1;
    pthread_mutex_unlock(&mx);
    return r;
}
static void start(dpage_t *p)
{
    if (wifi_down()) { p->state = DS_OFFLINE; return; }
    p->state = DS_LOADING;
    request(p, 0);
}
dpage_t *dn_page(int srv_i, const char *oid)
{
    dpage_t *p = NULL, *old = &pages[0];
    for (int i = 0; i < NPAGES; i++) {
        if (same(&pages[i], srv_i, oid)) { p = &pages[i]; break; }
        if (pages[i].used < old->used) old = &pages[i];
    }
    if (!p) {
        p = old;
        page_clear(p);
        p->srv = srv_i;
        snprintf(p->oid, sizeof p->oid, "%s", oid);
        start(p);
    } else if (p->state == DS_LOADING && !in_progress(p)) start(p);
    p->used = ++clock_used;
    return p;
}
dpage_t *dn_peek(int srv_i, const char *oid)
{
    for (int i = 0; i < NPAGES; i++)
        if (same(&pages[i], srv_i, oid)) { pages[i].used = ++clock_used; return &pages[i]; }
    return NULL;
}
void dn_retry(int srv_i, const char *oid)
{
    dpage_t *p = dn_page(srv_i, oid);
    if (p->state != DS_LOADING) start(p);
}
void dn_more(int srv_i, const char *oid)
{
    dpage_t *p = dn_page(srv_i, oid);
    if (p->state != DS_OK || !p->more) return;
    p->more = 2;
    request(p, p->raw);
}
void dn_cancel(void)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    job_pending = 0;
    pthread_mutex_unlock(&mx);
    for (int i = 0; i < NPAGES; i++) if (pages[i].more == 2) pages[i].more = 1;
}
static int *seq(int n)
{
    int *a = malloc(sizeof(int) * (size_t)(n ? n : 1));
    for (int i = 0; a && i < n; i++) a[i] = i;
    return a;
}
int dn_poll(void)
{
    int changed = 0;
    pthread_mutex_lock(&mx);
    if (pend_ready) {                                       /* nouvelle liste de serveurs : les pages ne valent plus */
        memcpy(srv, pend_srv, sizeof srv[0] * (size_t)pend_n);
        nsrv = pend_n;
        pend_ready = 0;
        for (int i = 0; i < NPAGES; i++) page_clear(&pages[i]);
        changed = 1;
    }
    if (!done_ready) { pthread_mutex_unlock(&mx); return changed; }
    result_t r = done;
    memset(&done, 0, sizeof done);
    done_ready = 0;
    pthread_mutex_unlock(&mx);
    dpage_t *p = NULL;
    for (int i = 0; i < NPAGES; i++)
        if (same(&pages[i], r.j.srv, r.j.oid)) p = &pages[i];
    if (!p) { result_free(&r); return changed; }
    if (r.j.offset == 0) {
        if (p->lib) lib_unref(p->lib);
        free(p->idx); free(p->row);
        p->lib = r.lib; p->row = r.row; p->idx = NULL;
        p->n = r.n; p->nt = r.lib ? r.nt : 0; p->more = r.more; p->state = r.state; p->raw = r.raw; p->nskip = r.nskip;
        r.lib = NULL; r.row = NULL;
        if (p->lib) p->idx = seq(p->nt);
        if (p->lib && !p->idx) { p->nt = 0; p->n = 0; }
    } else if (r.state != DS_OK || r.j.offset != p->raw) {
        p->more = 1;
    } else if (r.n) {
        dlrow_t *all = realloc(p->row, sizeof(dlrow_t) * (size_t)(p->n + r.n));
        lib_t *comp = p->lib || r.lib ? NULL : NULL;
        (void)comp;
        int ok = all != NULL;
        lib_t *nl = NULL;
        int *ni = NULL;
        if (ok && r.nt) {
            int *b = seq(r.nt);
            nl = b ? (p->lib ? lib_compose(p->lib, p->idx, p->nt, r.lib, b, r.nt) : lib_compose(r.lib, b, r.nt, NULL, NULL, 0)) : NULL;
            free(b);
            ni = nl ? seq(p->nt + r.nt) : NULL;
            ok = ni != NULL;
        }
        if (all) p->row = all;
        if (ok) {
            for (int k = 0; k < r.n; k++) {
                dlrow_t *d = &p->row[p->n + k];
                *d = r.row[k];
                if (d->ti >= 0) d->ti += p->nt;
            }
            if (nl) { if (p->lib) lib_unref(p->lib); free(p->idx); p->lib = nl; p->idx = ni; p->nt += r.nt; }
            p->n += r.n; p->raw += r.raw; p->more = r.more; p->nskip += r.nskip;
        } else {
            if (nl) lib_unref(nl);
            p->more = 0;
        }
    } else p->more = 0;
    result_free(&r);
    return 1;
}

int dn_track_url(const char *path, char *url, size_t n, int *kind)
{
    if (strncmp(path, "dl:", 3) || (path[3] != 'f' && path[3] != 'm' && path[3] != 'o') || path[4] != ':') return -1;
    if (snprintf(url, n, "%s", path + 5) >= (int)n) return -1;
    *kind = path[3];
    return 0;
}
/* nom court du format d'un titre : « FLAC », « MP3 », ou l'extension (« M4A », « WAV »...) */
void dn_format_name(const char *path, char *o, size_t n)
{
    if (path[3] == 'f') { snprintf(o, n, "FLAC"); return; }
    if (path[3] == 'm') { snprintf(o, n, "MP3"); return; }
    const char *u = path + 5, *q = u + strcspn(u, "?#"), *e = q;
    while (e > u && e[-1] != '.' && e[-1] != '/') e--;
    size_t l = (size_t)(q - e);
    if (e == u || e[-1] != '.' || !l || l > 5) { snprintf(o, n, "Audio"); return; }
    for (size_t i = 0; i < l && i + 1 < n; i++) o[i] = (char)toupper((unsigned char)e[i]);
    o[l < n - 1 ? l : n - 1] = 0;
}
