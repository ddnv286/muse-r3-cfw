/* browse.c : voir browse.h. Regles de l'annuaire (relues le 2026-12-08) : decouvrir les serveurs par DNS
 * (all.api.radio-browser.info puis resolution inverse), en prendre un au hasard et passer au suivant en cas d'echec,
 * s'identifier par le User-Agent (web.h), signaler chaque ecoute (/json/url/<uuid>), filtrer par code pays. */
#define _GNU_SOURCE
#include "app.h"
#include "browse.h"
#include "web.h"
#include "json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <pthread.h>
#include <netdb.h>
#include <sys/socket.h>
#include <netinet/in.h>

#define SUFFIX ".api.radio-browser.info"
#define MAX_SRV 6
#define TRIES 4

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static int started, state, want, count;
static unsigned gen, rev;
static char query[400], clicks[4][40];
static int nclick;
static rbst_t *res;
static webcancel_t cancel = {0, -1};
static char srv[MAX_SRV][64];                /* utilise par le seul fil de travail */
static int nsrv;

static void discover(void)
{
    struct addrinfo hints = {0}, *ai = NULL;
    hints.ai_socktype = SOCK_STREAM;
    nsrv = 0;
    if (getaddrinfo("all" SUFFIX, "443", &hints, &ai)) return;
    for (struct addrinfo *a = ai; a && nsrv < MAX_SRV; a = a->ai_next) {
        char h[80];
        if (getnameinfo(a->ai_addr, a->ai_addrlen, h, sizeof h, NULL, 0, NI_NAMEREQD)) continue;
        size_t l = strlen(h), s = strlen(SUFFIX);
        if (l <= s || l >= sizeof srv[0] || strcasecmp(h + l - s, SUFFIX)) continue;   /* un nom hors du domaine est ignore */
        int dup = 0;
        for (int i = 0; i < nsrv; i++) dup |= !strcasecmp(srv[i], h);
        if (!dup) snprintf(srv[nsrv++], sizeof srv[0], "%s", h);
    }
    freeaddrinfo(ai);
    L("annuaire : %d serveur(s) par resolution inverse", nsrv);
    if (!nsrv) {                                           /* resolution inverse indisponible : le nom commun, puis un serveur connu */
        snprintf(srv[nsrv++], sizeof srv[0], "all" SUFFIX);
        snprintf(srv[nsrv++], sizeof srv[0], "de1" SUFFIX);
        return;
    }
    for (int i = nsrv - 1; i > 0; i--) {                  /* ordre au hasard */
        int j = rand() % (i + 1);
        char t[64];
        memcpy(t, srv[i], sizeof t); memcpy(srv[i], srv[j], sizeof t); memcpy(srv[j], t, sizeof t);
    }
}
static int superseded(unsigned g)
{
    pthread_mutex_lock(&mx);
    int r = g != gen;
    pthread_mutex_unlock(&mx);
    return r;
}
/* GET sur un serveur de l'annuaire ; plusieurs essais, chacun sur le serveur suivant */
static unsigned char *fetch(const char *path, size_t max, unsigned g, int tries)
{
    if (!nsrv) discover();
    for (int k = 0; k < tries && nsrv; k++) {
        if (g && superseded(g)) return NULL;
        char url[520];
        snprintf(url, sizeof url, "https://%s%s", srv[k % nsrv], path);
        pthread_mutex_lock(&mx);
        cancel.stop = g && g != gen;
        pthread_mutex_unlock(&mx);
        unsigned char *b = web_get(url, max, NULL, &cancel);
        if (b) return b;
        /* les erreurs du serveur viennent par rafales : 1, 2 puis 3 s, interrompues par une nouvelle recherche */
        for (int t = 0; k + 1 < tries && t < (k + 1) * 5 && !(g && superseded(g)); t++) usleep(200000);
    }
    nsrv = 0;                                             /* redecouvrir la prochaine fois */
    return NULL;
}
static int playable(const char *codec)
{
    static const char *const ok[] = {"MP3", "AAC", "AAC+", "OGG", "FLAC", "OPUS"};
    for (unsigned i = 0; i < sizeof ok / sizeof ok[0]; i++) if (!strcasecmp(codec, ok[i])) return 1;
    return 0;
}
static int parse(const char *s, rbst_t *out)
{
    int n = 0;
    for (const char *e = js_first(s); e && n < RB_MAX; e = js_next(e)) {
        rbst_t *x = &out[n];
        char codec[24], url[301];
        memset(x, 0, sizeof *x);
        js_str(e, "codec", codec, sizeof codec);
        js_str(e, "url_resolved", url, sizeof url);
        if (js_int(e, "hls", 0) || !playable(codec) || strncasecmp(url, "http", 4) || strlen(url) >= sizeof x->url - 1) continue;
        if (!js_str(e, "stationuuid", x->uuid, sizeof x->uuid) || !js_str(e, "name", x->name, sizeof x->name)) continue;
        if (!x->uuid[0] || strspn(x->uuid, "0123456789abcdefABCDEF-") != strlen(x->uuid)) continue;
        const char *nm = x->name + strspn(x->name, " ");
        if (!*nm) continue;
        memmove(x->name, nm, strlen(nm) + 1);
        snprintf(x->url, sizeof x->url, "%s", url);
        snprintf(x->codec, sizeof x->codec, "%s", codec);
        js_str(e, "countrycode", x->cc, sizeof x->cc);
        x->bitrate = (int)js_int(e, "bitrate", 0);
        n++;
    }
    return n;
}
static void *worker(void *arg)
{
    (void)arg;
    if (nice(10)) {}
    for (;;) {
        pthread_mutex_lock(&mx);
        while (!want && !nclick) pthread_cond_wait(&cv, &mx);
        if (nclick) {
            char path[80];
            snprintf(path, sizeof path, "/json/url/%s", clicks[0]);
            memmove(clicks[0], clicks[1], sizeof clicks[0] * 3);
            nclick--;
            pthread_mutex_unlock(&mx);
            free(fetch(path, 8192, 0, 2));
            continue;
        }
        want = 0;
        unsigned g = gen;
        char path[400];
        snprintf(path, sizeof path, "%s", query);
        pthread_mutex_unlock(&mx);

        unsigned char *b = fetch(path, 768 * 1024, g, TRIES);
        rbst_t *tmp = b ? malloc(sizeof *tmp * RB_MAX) : NULL;
        int n = tmp ? parse((const char *)b, tmp) : 0;
        free(b);
        pthread_mutex_lock(&mx);
        if (g == gen) {
            free(res);
            res = NULL;
            count = 0;
            if (tmp) {
                res = tmp;                          /* garde telle quelle : 25 Ko au plus, liberee en quittant la liste */
                tmp = NULL;
                count = n;
                state = RB_OK;
            } else
                state = RB_ERR;
            rev++;
            if (state == RB_ERR) L("annuaire : pas de reponse");
            else L("annuaire : %d station(s)", count);
        }
        pthread_mutex_unlock(&mx);
        free(tmp);
    }
    return NULL;
}
static int ensure(void)                      /* verrou tenu */
{
    if (!started) {
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&at, 256 * 1024);
        started = pthread_create(&t, &at, worker, NULL) == 0;
        pthread_attr_destroy(&at);
    }
    return started;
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
/* les valeurs viennent de listes de l'application, mais on les encode quand meme */
static void param(char *q, size_t n, const char *key, const char *val)
{
    size_t l = strlen(q);
    l += (size_t)snprintf(q + l, n - l, "&%s=", key);
    for (const unsigned char *p = (const unsigned char *)val; *p && l + 4 < n; p++)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-') { q[l++] = (char)*p; q[l] = 0; }
        else l += (size_t)snprintf(q + l, n - l, "%%%02X", *p);
}
void rb_search(const char *tag, const char *cc, int lossless, int min_kbps)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    free(res);
    res = NULL;
    count = 0;
    rev++;
    if (wifi_down()) { state = RB_OFFLINE; want = 0; pthread_mutex_unlock(&mx); return; }
    snprintf(query, sizeof query, "/json/stations/search?limit=%d&order=clickcount&reverse=true&hidebroken=true", RB_MAX);
    if (tag && *tag) { param(query, sizeof query, "tag", tag); param(query, sizeof query, "tagExact", "true"); }
    if (cc && *cc) param(query, sizeof query, "countrycode", cc);
    if (lossless) param(query, sizeof query, "codec", "FLAC");
    else if (min_kbps > 0) {                  /* le debit annonce d'un flux FLAC vaut souvent 0 : pas de filtre avec « Sans perte » */
        char v[12];
        snprintf(v, sizeof v, "%d", min_kbps);
        param(query, sizeof query, "bitrateMin", v);
    }
    state = ensure() ? RB_BUSY : RB_ERR;
    want = state == RB_BUSY;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
}
unsigned rb_find(const char *name)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    free(res);
    res = NULL;
    count = 0;
    rev++;
    unsigned token = gen;
    if (wifi_down()) { state = RB_OFFLINE; want = 0; pthread_mutex_unlock(&mx); return token; }
    snprintf(query, sizeof query, "/json/stations/search?limit=%d&order=clickcount&reverse=true&hidebroken=true", RB_FIND_MAX);
    param(query, sizeof query, "name", name);
    state = ensure() ? RB_BUSY : RB_ERR;
    want = state == RB_BUSY;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
    return token;
}
unsigned rb_token(void)
{
    pthread_mutex_lock(&mx);
    unsigned r = gen;
    pthread_mutex_unlock(&mx);
    return r;
}
void rb_cancel(void)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    free(res);
    res = NULL;
    count = 0;
    want = 0;
    state = RB_IDLE;
    rev++;
    pthread_mutex_unlock(&mx);
}
int rb_state(void)
{
    pthread_mutex_lock(&mx);
    int r = state;
    pthread_mutex_unlock(&mx);
    return r;
}
int rb_count(void)
{
    pthread_mutex_lock(&mx);
    int r = count;
    pthread_mutex_unlock(&mx);
    return r;
}
int rb_get(int i, rbst_t *out)
{
    pthread_mutex_lock(&mx);
    int ok = i >= 0 && i < count;
    if (ok) *out = res[i];
    pthread_mutex_unlock(&mx);
    return ok;
}
unsigned rb_rev(void)
{
    pthread_mutex_lock(&mx);
    unsigned r = rev;
    pthread_mutex_unlock(&mx);
    return r;
}
void rb_click(const char *uuid)
{
    size_t l = strlen(uuid);
    if (!l || l >= sizeof clicks[0] || strspn(uuid, "0123456789abcdefABCDEF-") != l) return;
    pthread_mutex_lock(&mx);
    if (nclick < 4 && ensure()) { snprintf(clicks[nclick++], sizeof clicks[0], "%s", uuid); pthread_cond_signal(&cv); }
    pthread_mutex_unlock(&mx);
}
