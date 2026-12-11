/* subsonic.c : voir subsonic.h. Authentification de l'API : u, t = md5(mot de passe + sel), s = sel, neuf a chaque demande.
 * Le mot de passe est donc garde sur l'appareil (online.conf, lisible par root seul). */
#define _GNU_SOURCE
#include "app.h"
#include "subsonic.h"
#include "fwupd.h"
#include "web.h"
#include "json.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <pthread.h>
#include <time.h>

#define CONF DATA_DIR "/online.conf"

/* ------------------------------------------------------------------ reglages en ligne */
static pthread_mutex_t cmx = PTHREAD_MUTEX_INITIALIZER;

static int get_locked(const char *key, char *out, size_t n)
{
    out[0] = 0;
    FILE *f = fopen(CONF, "r");
    char l[256];
    size_t kl = strlen(key);
    while (f && fgets(l, sizeof l, f)) {
        if (strncmp(l, key, kl) || l[kl] != '=') continue;
        l[strcspn(l, "\r\n")] = 0;
        snprintf(out, n, "%s", l + kl + 1);
    }
    if (f) fclose(f);
    return out[0] != 0;
}
int onl_get(const char *key, char *out, size_t n)
{
    pthread_mutex_lock(&cmx);
    int r = get_locked(key, out, n);
    pthread_mutex_unlock(&cmx);
    return r;
}
int onl_flag(const char *key, int def)
{
    char v[8];
    return onl_get(key, v, sizeof v) ? v[0] != '0' : def;
}
int onl_set(const char *key, const char *val)
{
    if (strpbrk(val, "\r\n")) return -1;
    pthread_mutex_lock(&cmx);
    int fd = open(CONF ".tmp", O_WRONLY | O_CREAT | O_TRUNC, 0600);
    FILE *w = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!w) { if (fd >= 0) close(fd); pthread_mutex_unlock(&cmx); return -1; }
    FILE *f = fopen(CONF, "r");
    char l[256];
    size_t kl = strlen(key);
    while (f && fgets(l, sizeof l, f)) {
        if (!strncmp(l, key, kl) && l[kl] == '=') continue;
        fputs(l, w);
        if (l[0] && l[strlen(l) - 1] != '\n') fputc('\n', w);
    }
    if (f) fclose(f);
    if (val[0]) fprintf(w, "%s=%s\n", key, val);
    int ok = !ferror(w) && !fflush(w) && !fsync(fileno(w));
    ok = !fclose(w) && ok;
    if (ok) ok = !rename(CONF ".tmp", CONF);
    if (!ok) unlink(CONF ".tmp");
    pthread_mutex_unlock(&cmx);
    return ok ? 0 : -1;
}

/* ------------------------------------------------------------------ compte et adresses */
static pthread_mutex_t amx = PTHREAD_MUTEX_INITIALIZER;
static struct { int loaded; char url[NV_URL_MAX + 1], user[NV_USER_MAX + 1], pass[NV_PASS_MAX + 1]; } acc;

static void acc_load(void)                              /* amx tenu */
{
    if (acc.loaded) return;
    acc.loaded = 1;
    onl_get("navidrome_url", acc.url, sizeof acc.url);
    onl_get("navidrome_user", acc.user, sizeof acc.user);
    onl_get("navidrome_pass", acc.pass, sizeof acc.pass);
}
void nv_reload(void)
{
    pthread_mutex_lock(&amx);
    memset(&acc, 0, sizeof acc);
    pthread_mutex_unlock(&amx);
}
int nv_configured(void)
{
    pthread_mutex_lock(&amx);
    acc_load();
    int r = acc.url[0] && acc.user[0] && acc.pass[0];
    pthread_mutex_unlock(&amx);
    return r;
}
int nv_clean_url(const char *in, char *out, size_t n)
{
    while (*in == ' ') in++;
    const char *host = in;
    const char *scheme = "http://";
    if (!strncasecmp(in, "http://", 7)) host = in + 7;
    else if (!strncasecmp(in, "https://", 8)) { host = in + 8; scheme = "https://"; }
    size_t l = strcspn(host, " ?#");
    const char *app = strstr(host, "/app");              /* adresse copiee du navigateur : « .../app/#/... » */
    if (app && (size_t)(app - host) < l && (!app[4] || app[4] == '/' || app[4] == ' ')) l = (size_t)(app - host);
    while (l && host[l - 1] == '/') l--;
    if (!l || host[0] == '/' || host[0] == ':') return -1;
    for (size_t i = 0; i < l; i++) if ((unsigned char)host[i] <= ' ' || host[i] == '@' || host[i] == '"') return -1;
    return snprintf(out, n, "%s%.*s", scheme, (int)l, host) < (int)n ? 0 : -1;
}
void nv_encode(char *out, size_t n, const char *s)
{
    size_t l = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && l + 4 < n; p++)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '.' || *p == '_') out[l++] = (char)*p;
        else l += (size_t)snprintf(out + l, n - l, "%%%02X", *p);
    out[l] = 0;
}
static void salt(char out[13])
{
    unsigned char r[6];
    FILE *f = fopen("/dev/urandom", "r");
    if (!f || fread(r, 1, sizeof r, f) != sizeof r)
        for (unsigned i = 0; i < sizeof r; i++) r[i] = (unsigned char)(rand() ^ (int)(mono() * 1000) >> i);
    if (f) fclose(f);
    for (int i = 0; i < 6; i++) snprintf(out + 2 * i, 3, "%02x", r[i]);
}
int nv_url(char *out, size_t n, const char *method, const char *params)
{
    char s[13], t[33], both[NV_PASS_MAX + 16], user[NV_USER_MAX * 3 + 4];
    pthread_mutex_lock(&amx);
    acc_load();
    int ok = acc.url[0] && acc.user[0] && acc.pass[0];
    if (ok) {
        salt(s);
        snprintf(both, sizeof both, "%s%s", acc.pass, s);
        md5_string(both, t);
        nv_encode(user, sizeof user, acc.user);
        ok = snprintf(out, n, "%s/rest/%s?%s%su=%s&t=%s&s=%s&v=1.16.1&c=tierce&f=json", acc.url, method, params, params[0] ? "&" : "",
                      user, t, s) < (int)n;
    }
    pthread_mutex_unlock(&amx);
    return ok ? 0 : -1;
}
int nv_base(char *out, size_t n)
{
    pthread_mutex_lock(&amx);
    acc_load();
    int ok = acc.url[0] && acc.user[0] && acc.pass[0];
    snprintf(out, n, "%s", ok ? acc.url : "");
    pthread_mutex_unlock(&amx);
    return ok ? 0 : -1;
}
int nv_id_ok(const char *id)
{
    size_t l = strlen(id);
    return l && l <= 64 && strspn(id, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-_") == l;
}
static int by_id(char *out, size_t n, const char *method, const char *id, const char *more)
{
    char p[160];
    if (!nv_id_ok(id)) return -1;
    snprintf(p, sizeof p, "id=%s%s", id, more);
    return nv_url(out, n, method, p);
}
int nv_stream_url(const char *id, int mp3, char *out, size_t n)
{
    return by_id(out, n, "stream", id, mp3 ? "&format=mp3&maxBitRate=320" : "&format=raw");
}
int nv_download_url(const char *id, char *out, size_t n) { return by_id(out, n, "download", id, ""); }
int nv_cover_url(const char *cover_id, int px, char *out, size_t n)
{
    char m[24];
    snprintf(m, sizeof m, "&size=%d", px);
    return by_id(out, n, "getCoverArt", cover_id, m);
}

/* ------------------------------------------------------------------ une demande sans resultat attendu */
/* 0 : accepte ; 1 : le serveur refuse (*code rempli) ; -1 : pas de reponse */
static int simple(const char *method, const char *params, int *code, char *version, size_t nv)
{
    char url[512];
    if (code) *code = 0;
    if (nv_url(url, sizeof url, method, params)) return -1;
    size_t len = 0;
    char *doc = (char *)web_get(url, 64 * 1024, &len, NULL);
    const char *r = doc ? js_find(doc, "subsonic-response") : NULL;
    int rc = -1;
    if (r) {
        char st[16] = "";
        js_str(r, "status", st, sizeof st);
        rc = strcmp(st, "ok") ? 1 : 0;
        const char *e = js_find(r, "error");
        if (code && e) *code = (int)js_int(e, "code", 0);
        if (version) {
            char t[24] = "", v[32] = "";
            js_str(r, "type", t, sizeof t);
            js_str(r, "serverVersion", v, sizeof v);
            if (v[0]) v[strcspn(v, " ")] = 0;
            snprintf(version, nv, "%s%s%s", !strcmp(t, "navidrome") ? "Navidrome" : tr("Serveur Subsonic"), v[0] ? " " : "", v);
        }
    }
    free(doc);
    return rc;
}

static pthread_mutex_t tmx = PTHREAD_MUTEX_INITIALIZER;
static int test_state;
static char test_msg[96];

static int detached(void *(*fn)(void *))
{
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    int ok = pthread_create(&t, &at, fn, NULL) == 0;
    pthread_attr_destroy(&at);
    return ok;
}
static void *test_thread(void *arg)
{
    (void)arg;
    char v[64] = "", msg[96];
    int code = 0, rc = simple("ping", "", &code, v, sizeof v);
    if (rc == 0) snprintf(msg, sizeof msg, tr("Connecté · %s"), v);
    else if (rc == 1) snprintf(msg, sizeof msg, code == 40 || code == 41 ? tr("Identifiant ou mot de passe refusé") : tr("Le serveur refuse (erreur %d)"), code);
    else snprintf(msg, sizeof msg, tr("Serveur injoignable à cette adresse"));
    L("navidrome : essai de connexion %s", rc == 0 ? "reussi" : rc == 1 ? "refuse" : "sans reponse");
    pthread_mutex_lock(&tmx);
    snprintf(test_msg, sizeof test_msg, "%s", msg);
    test_state = 2;
    pthread_mutex_unlock(&tmx);
    return NULL;
}
void nv_test_start(void)
{
    pthread_mutex_lock(&tmx);
    if (!nv_configured()) { snprintf(test_msg, sizeof test_msg, tr("Remplis les trois champs")); test_state = 2; }
    else if (test_state != 1) test_state = detached(test_thread) ? 1 : 0;
    pthread_mutex_unlock(&tmx);
}
int nv_test_state(char *msg, size_t n)
{
    pthread_mutex_lock(&tmx);
    int s = test_state;
    snprintf(msg, n, "%s", s == 2 ? test_msg : "");
    pthread_mutex_unlock(&tmx);
    return s;
}

/* ------------------------------------------------------------------ ecoutes et favoris : un fil, une petite file */
#define QN 24
typedef struct { char what; char id[44]; long long when; int tries; } act_t;       /* n : en cours, s : ecoute, + / - : favori */
static pthread_mutex_t qmx = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t qcv = PTHREAD_COND_INITIALIZER;
static act_t q[QN];
static int nq, q_started, star_bad;
#define OV_N 48
static struct { char id[44]; int on; } ov[OV_N];                  /* favoris changes ici : l'emportent sur les listes deja recues */
static int ov_next;

static void ov_set(const char *id, int on)                        /* qmx tenu */
{
    int i = 0;
    while (i < OV_N && strcmp(ov[i].id, id)) i++;
    if (i == OV_N) { i = ov_next; ov_next = (ov_next + 1) % OV_N; }
    snprintf(ov[i].id, sizeof ov[i].id, "%s", id);
    ov[i].on = on;
}
int nv_starred(const char *id, int dflt)
{
    pthread_mutex_lock(&qmx);
    int r = dflt;
    for (int i = 0; i < OV_N; i++) if (ov[i].id[0] && !strcmp(ov[i].id, id)) r = ov[i].on;
    pthread_mutex_unlock(&qmx);
    return r;
}
static void *q_thread(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&qmx);
    for (;;) {
        while (!nq) pthread_cond_wait(&qcv, &qmx);
        act_t a = q[0];
        pthread_mutex_unlock(&qmx);
        char p[160];
        if (a.what == '+' || a.what == '-') snprintf(p, sizeof p, "id=%s", a.id);
        else if (a.what == 's') snprintf(p, sizeof p, "id=%s&submission=true&time=%lld000", a.id, a.when);
        else snprintf(p, sizeof p, "id=%s&submission=false", a.id);
        int code = 0;
        int rc = simple(a.what == '+' ? "star" : a.what == '-' ? "unstar" : "scrobble", p, &code, NULL, 0);
        if (a.what == 's' && rc == 0) L("navidrome : ecoute comptee");
        else if ((a.what == '+' || a.what == '-') && rc == 0) L("navidrome : favori %s", a.what == '+' ? "ajoute" : "retire");
        else if (rc) L("navidrome : demande « %c » %s", a.what, rc > 0 ? "refusee" : "sans reponse");
        pthread_mutex_lock(&qmx);
        /* sans reponse : on garde (sauf « en cours d'ecoute », perime), et on reessaie plus tard */
        int keep = rc < 0 && a.what != 'n' && a.tries < (a.what == 's' ? 60 : 2);
        if (nq && q[0].what == a.what && !strcmp(q[0].id, a.id) && q[0].when == a.when) {
            if (keep) q[0].tries++;
            else {
                memmove(q, q + 1, sizeof *q * (size_t)(--nq));
                if (rc && (a.what == '+' || a.what == '-')) { star_bad = 1; ov_set(a.id, a.what == '-'); }
            }
        }
        if (keep) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += a.what == 's' ? 30 : 3;
            pthread_cond_timedwait(&qcv, &qmx, &ts);
        }
    }
    return NULL;
}
static void post(char what, const char *id, long long when)       /* qmx tenu */
{
    if (!q_started) q_started = detached(q_thread);
    if (nq == QN) memmove(q, q + 1, sizeof *q * (size_t)(--nq));
    act_t *a = &q[nq++];
    memset(a, 0, sizeof *a);
    a->what = what;
    snprintf(a->id, sizeof a->id, "%s", id);
    a->when = when;
    pthread_cond_signal(&qcv);
}
void nv_star(const char *id, int on)
{
    if (!nv_id_ok(id)) return;
    pthread_mutex_lock(&qmx);
    ov_set(id, on);
    post(on ? '+' : '-', id, (long long)time(NULL));
    pthread_mutex_unlock(&qmx);
}
int nv_star_failed(void)
{
    pthread_mutex_lock(&qmx);
    int r = star_bad;
    star_bad = 0;
    pthread_mutex_unlock(&qmx);
    return r;
}

void nv_play_tick(const char *path, int playing, uint32_t pos_ms, uint32_t dur_ms)
{
    static char id[44];
    static uint32_t last_pos;
    static long long heard, since;
    static int now_sent, counted;
    static double last_t;
    const char *cur = !strncmp(path, "nv:", 3) && strlen(path) > 5 ? path + 5 : "";
    double t = mono();
    int restart = counted && pos_ms < 5000 && last_pos > pos_ms + 5000;      /* le meme titre repart du debut */
    if (strcmp(cur, id) || restart) {
        snprintf(id, sizeof id, "%s", cur);
        heard = 0; now_sent = counted = 0;
        last_pos = pos_ms;
        since = (long long)time(NULL);
    }
    if (id[0] && playing) {
        long long d = (long long)pos_ms - last_pos;
        if (d > 0 && d <= (long long)((t - last_t) * 1000) + 3000) heard += d;         /* un saut dans le titre ne compte pas */
        pthread_mutex_lock(&qmx);
        if (!now_sent) { post('n', id, since); now_sent = 1; }
        long long need = dur_ms && dur_ms / 2 < 240000 ? dur_ms / 2 : 240000;
        if (!counted && heard >= need) { post('s', id, since); counted = 1; }
        pthread_mutex_unlock(&qmx);
    }
    last_pos = pos_ms;
    last_t = t;
}
