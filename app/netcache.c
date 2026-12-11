/* netcache.c : voir netcache.h. */
#define _GNU_SOURCE
#include "app.h"
#include "netcache.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <pthread.h>
#include <time.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

#define MAXIV 24
#define CHUNK 16384
#define STALL_S 40                         /* sans un octet depuis si longtemps : abandon */
#define JUMP (1024 * 1024)                 /* lecteur plus loin que cela devant le telechargement : on saute (une nouvelle connexion coute plus que 1 Mo) */
#define REBUF (512 * 1024)                 /* lecteur rattrape par le telechargement : on attend cette avance avant de repartir */
#define AHEAD (6LL << 20)                  /* le telechargement n'avance pas plus loin que cela devant le lecteur (memoire cache du noyau) */
#define MARGIN (8LL << 20)                 /* place a laisser libre sur la carte */

typedef struct { long long a, b; } iv_t;    /* [a, b[ recu */
struct nc {
    pthread_mutex_t m;
    pthread_cond_t cv;
    char url[512];
    int fd, stop, failed, done, norange;
    long long size, pos;                   /* pos : position du lecteur */
    iv_t iv[MAXIV];
    int niv;
    webcancel_t *cancel;
    web_t *first;                          /* connexion deja ouverte a l'octet 0 */
    pthread_t th;
    int th_ok;
    double last_data;
    int playing;                           /* le decodeur a fini d'ouvrir et de se positionner : lecture en cours */
    long long dropped;                     /* octets deja rendus au noyau (posix_fadvise) */
};

static double mono_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static int cut_off(const nc_t *c) { return c->stop || (c->cancel && c->cancel->stop); }     /* arret demande, ou titre abandonne par le lecteur */
static void wait_ms(nc_t *c, int ms)       /* verrou tenu */
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    t.tv_sec += ms / 1000;                              /* pas de ms * 1000000 : deborde sur 32 bits des 2,1 s */
    t.tv_nsec += (long)(ms % 1000) * 1000000L;
    while (t.tv_nsec >= 1000000000L) { t.tv_nsec -= 1000000000L; t.tv_sec++; }
    pthread_cond_timedwait(&c->cv, &c->m, &t);
}
/* fin de l'intervalle recu qui contient p, ou p si p n'est pas recu */
static long long covered_to(const nc_t *c, long long p)
{
    for (int i = 0; i < c->niv; i++) if (p >= c->iv[i].a && p < c->iv[i].b) return c->iv[i].b;
    return p;
}
static int add_iv(nc_t *c, long long a, long long b)
{
    int i = 0;
    while (i < c->niv && c->iv[i].b < a) i++;
    int j = i;
    while (j < c->niv && c->iv[j].a <= b) { if (c->iv[j].a < a) a = c->iv[j].a; if (c->iv[j].b > b) b = c->iv[j].b; j++; }
    if (j == i) {                                      /* nouvel intervalle */
        if (c->niv == MAXIV) return -1;
        memmove(&c->iv[i + 1], &c->iv[i], sizeof(iv_t) * (size_t)(c->niv - i));
        c->niv++;
        c->iv[i] = (iv_t){a, b};
        return 0;
    }
    c->iv[i] = (iv_t){a, b};
    memmove(&c->iv[i + 1], &c->iv[j], sizeof(iv_t) * (size_t)(c->niv - j));
    c->niv -= j - i - 1;
    return 0;
}
/* premier octet manquant a partir de q ; -1 si plus rien ne manque jusqu'a la fin */
static long long first_missing(const nc_t *c, long long q)
{
    for (;;) {
        if (q >= c->size) return -1;
        long long e = covered_to(c, q);
        if (e == q) return q;
        q = e;
    }
}
/* prochain octet a aller chercher : a partir du lecteur, sinon depuis le debut ; -1 si tout est la */
static long long next_target(const nc_t *c)
{
    long long t = first_missing(c, c->pos);
    return t >= 0 ? t : first_missing(c, 0);
}

static void *loader(void *arg)
{
    nc_t *c = arg;
    unsigned char buf[CHUNK];
    int tries = 0;
    pthread_mutex_lock(&c->m);
    while (!cut_off(c) && !c->failed) {
        long long off = next_target(c);
        if (off < 0) { c->done = 1; pthread_cond_broadcast(&c->cv); break; }
        if (c->norange) off = 0;
        web_t *w = NULL;
        webresp_t r;
        memset(&r, 0, sizeof r);
        if (c->first && off == 0) { w = c->first; c->first = NULL; r.status = 200; }
        pthread_mutex_unlock(&c->m);
        if (!w) w = web_open(c->url, off, 0, &r, c->cancel);
        pthread_mutex_lock(&c->m);
        if (!w) {
            if (cut_off(c)) break;
            if (r.status >= 400 && r.status < 500) { c->failed = 1; break; }
            if (mono_s() - c->last_data > STALL_S) { c->failed = 1; break; }
            int back = 1 << (tries < 4 ? tries : 4);
            tries++;
            wait_ms(c, back * 1000);
            continue;
        }
        if (off > 0 && r.status != 206) {                 /* serveur qui ignore « Range » : tout vient du debut */
            c->norange = 1;
            pthread_mutex_unlock(&c->m);
            web_close(w);
            pthread_mutex_lock(&c->m);
            continue;
        }
        long long cur = off;
        for (;;) {
            pthread_mutex_unlock(&c->m);
            int n = web_read(w, buf, (int)sizeof buf);
            if (n > 0 && cur + n > c->size) n = (int)(c->size - cur);
            if (n > 0) {
                int wr = 0;
                while (wr < n) { ssize_t k = pwrite(c->fd, buf + wr, (size_t)(n - wr), (off_t)(cur + wr)); if (k <= 0) break; wr += (int)k; }
                if (wr < n) n = -2;                                /* disque plein */
            }
            pthread_mutex_lock(&c->m);
            if (cut_off(c)) break;
            if (n == -2) { c->failed = 1; break; }
            if (n <= 0) break;
            if (add_iv(c, cur, cur + n)) { c->failed = 1; break; }
            cur += n;
            c->last_data = mono_s();
            if (cur - c->dropped >= (2 << 20) + (1 << 20) && c->pos > c->dropped + (2 << 20)) {      /* pages deja lues : le noyau peut les rendre */
                long long upto = c->pos - (1 << 20);
                posix_fadvise(c->fd, 0, (off_t)upto, POSIX_FADV_DONTNEED);
                c->dropped = upto;
            }
            tries = 0;
            pthread_cond_broadcast(&c->cv);
            if (covered_to(c, cur) != cur && !c->norange) break;                /* on a rejoint un morceau deja recu */
            if (cur >= c->size) break;
            while (!cut_off(c) && !c->failed && c->pos >= off && c->pos <= cur && cur - c->pos > AHEAD) wait_ms(c, 200);       /* assez d'avance */
            if (cut_off(c)) break;
            /* le lecteur a saute ailleurs : on le suit */
            long long rp = c->pos;
            if (!c->norange && covered_to(c, rp) == rp && (rp < off || rp > cur + JUMP)) break;
        }
        pthread_mutex_unlock(&c->m);
        web_close(w);
        pthread_mutex_lock(&c->m);
        if (!cut_off(c) && !c->failed && mono_s() - c->last_data > STALL_S) c->failed = 1;
        if (!cut_off(c) && !c->failed && cur == off) { wait_ms(c, 1000 << (tries < 3 ? tries : 3)); tries++; }
    }
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->m);
    return NULL;
}

static int pick_dir(long long size, char *path, size_t n)
{
    static const char *const dirs[] = {"/mnt/sd_0/.hibyui_cache", DATA_DIR "/cache", "/tmp/hibyui_cache"};
    for (int i = 0; i < 3; i++) {
        long long need = size + (i == 2 ? 6LL << 20 : MARGIN);
        if (i == 2 && size > (6LL << 20)) continue;
        if (i == 0 && access("/mnt/sd_0", W_OK)) continue;
        mkdir(dirs[i], 0700);
        struct statvfs v;
        if (statvfs(dirs[i], &v) || (long long)v.f_bavail * (long long)v.f_frsize < need) continue;
        snprintf(path, n, "%s/nc_XXXXXX", dirs[i]);
        return 0;
    }
    return -1;
}
nc_t *nc_open(const char *url, webcancel_t *cancel)
{
    if (strlen(url) >= sizeof ((nc_t *)0)->url) return NULL;
    webresp_t r;
    memset(&r, 0, sizeof r);
    web_t *w = web_open(url, 0, 0, &r, cancel);
    if (!w) return NULL;
    if (r.length <= 0) { L("netcache : taille inconnue"); web_close(w); return NULL; }
    char path[96];
    if (pick_dir(r.length, path, sizeof path)) { L("netcache : pas de place pour %lld octets", r.length); web_close(w); return NULL; }
    int fd = mkstemp(path);
    if (fd < 0) { web_close(w); return NULL; }
    unlink(path);                                      /* plus aucun nom : le fichier disparait a la fermeture, meme apres un plantage */
    nc_t *c = calloc(1, sizeof *c);
    if (!c) { close(fd); web_close(w); return NULL; }
    snprintf(c->url, sizeof c->url, "%s", url);
    c->fd = fd; c->size = r.length; c->cancel = cancel; c->first = w;
    c->last_data = mono_s();
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_cond_init(&c->cv, &ca);
    pthread_condattr_destroy(&ca);
    pthread_mutex_init(&c->m, NULL);
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setstacksize(&at, 128 * 1024);
    c->th_ok = pthread_create(&c->th, &at, loader, c) == 0;
    pthread_attr_destroy(&at);
    if (!c->th_ok) { nc_close(c); return NULL; }
    return c;
}
int nc_read(void *p, uint8_t *buf, int n)
{
    nc_t *c = p;
    pthread_mutex_lock(&c->m);
    if (c->pos >= c->size) { pthread_mutex_unlock(&c->m); return 0; }
    double t0 = mono_s();
    long long e;
    int starved = 0;
    for (;;) {
        e = covered_to(c, c->pos);
        long long need = starved && c->playing ? (c->size - c->pos < REBUF ? c->size - c->pos : REBUF) : 1;     /* panne seche en cours de lecture : un peu d'avance */
        if (e - c->pos >= need) break;
        if (cut_off(c) || c->failed || mono_s() - t0 > STALL_S) {
            if (e > c->pos && !cut_off(c) && !c->failed) break;                                       /* delai : on rend ce qui est la */
            pthread_mutex_unlock(&c->m);
            return -1;
        }
        starved = 1;
        pthread_cond_broadcast(&c->cv);                 /* le chargeur regarde ou est le lecteur */
        wait_ms(c, 500);
    }
    long long avail = e - c->pos;
    if (n > avail) n = (int)avail;
    long long at = c->pos;
    pthread_mutex_unlock(&c->m);
    ssize_t k = pread(c->fd, buf, (size_t)n, (off_t)at);
    if (k <= 0) return -1;
    pthread_mutex_lock(&c->m);
    c->pos = at + k;
    pthread_mutex_unlock(&c->m);
    return (int)k;
}
int64_t nc_seek(void *p, int64_t off, int whence)
{
    nc_t *c = p;
    if (whence == 0x10000) return c->size;
    pthread_mutex_lock(&c->m);
    long long t = whence == 0 ? off : whence == 1 ? c->pos + off : whence == 2 ? c->size + off : -1;
    if (t < 0 || t > c->size) { pthread_mutex_unlock(&c->m); return -1; }
    c->pos = t;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->m);
    return t;
}
void nc_playing(nc_t *c) { pthread_mutex_lock(&c->m); c->playing = 1; pthread_mutex_unlock(&c->m); }
int nc_failed(nc_t *c) { pthread_mutex_lock(&c->m); int r = c->failed; pthread_mutex_unlock(&c->m); return r; }
int nc_done(nc_t *c) { pthread_mutex_lock(&c->m); int r = c->done; pthread_mutex_unlock(&c->m); return r; }
long long nc_size(nc_t *c) { return c->size; }
void nc_close(nc_t *c)
{
    if (!c) return;
    pthread_mutex_lock(&c->m);
    c->stop = 1;
    pthread_cond_broadcast(&c->cv);
    pthread_mutex_unlock(&c->m);
    if (c->cancel) web_abort(c->cancel);
    if (c->th_ok) pthread_join(c->th, NULL);
    if (c->first) web_close(c->first);
    close(c->fd);
    pthread_mutex_destroy(&c->m);
    pthread_cond_destroy(&c->cv);
    free(c);
}
