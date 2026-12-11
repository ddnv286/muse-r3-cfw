/* radio.c : voir radio.h.
 * Favoris (DATA_DIR/radio_fav) : une station par ligne ; son identifiant seul pour une station integree, et
 * « id TAB nom TAB adresse TAB codec TAB debit » pour une station de l'annuaire.
 * Logos : une image posee sur la carte (radio_logos/<id>.jpg ou .png, ou le dossier cache .radio_logos) passe avant tout
 * et sa version reduite reste sur la carte ; sinon, pour Radio Paradise, l'image de la chaine est telechargee une fois dans
 * DATA_DIR. Le dossier cache n'est vu d'aucune version de la bibliotheque : y deposer des images ne change pas l'index. */
#define _GNU_SOURCE
#include "app.h"
#include "radio.h"
#include "web.h"
#include "json.h"
#include <stdio.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/stat.h>

#define LOGO_DIR DATA_DIR "/radio"
#define SD_LOGOS "/mnt/sd_0/radio_logos"          /* depose par l'utilisateur : prioritaire */
#define SD_HIDDEN "/mnt/sd_0/.radio_logos"
#define SD_CACHE SD_HIDDEN "/.cache"
#define FAV_FILE DATA_DIR "/radio_fav"
#define LAST_FILE DATA_DIR "/radio_last"
#define LIKED_FILE DATA_DIR "/radio_liked"
#define ART_FILE "/tmp/hibyui_art.rgb"           /* en memoire vive : une pochette par titre n'use pas la flash */
#define LIKED_MAX 200
#define HIST_MAX 24
#define LOGO_BYTES (RADIO_LOGO_PX * RADIO_LOGO_PX * 2)

#define RPS "https://stream.radioparadise.com/"
#define RP(id, chan, label, slug) {"rp-" id, label, RGRP_PARADISE, chan, \
    {RPS slug "-flacm", RPS slug "-320", RPS slug "-128"}, {"FLAC", "AAC 320", "AAC 128"}}
#define RFS "https://icecast.radiofrance.fr/"
#define RF(id, label) {id, label, RGRP_FRANCE, -1, {RFS id "-hifi.aac", RFS id "-midfi.mp3", NULL}, {"AAC 192", "MP3 128", NULL}}

static const station_t ST[] = {
    {"rp-main", "The Main Mix", RGRP_PARADISE, 0, {RPS "flacm", RPS "aac-320", RPS "aac-128"}, {"FLAC", "AAC 320", "AAC 128"}},
    RP("mellow", 1, "Mellow Mix", "mellow"),
    RP("rock", 2, "RockIt!", "rock"),
    RP("global", 3, "The Globe", "global"),
    RP("beyond", 5, "Beyond...", "beyond"),
    RP("velvet", 9, "Velvet", "velvet"),
    RP("parasoul", 13, "ParaSoul", "parasoul"),
    {"rp-serenity", "Serenity", RGRP_PARADISE, 42, {RPS "serenity-flac", RPS "serenity", NULL}, {"FLAC", "AAC 64", NULL}},
    RP("kfat", 945, "KFAT", "kfat"),
    RF("fip", "FIP"),
    RF("fiprock", "FIP Rock"),
    RF("fipjazz", "FIP Jazz"),
    RF("fipgroove", "FIP Groove"),
    RF("fipworld", "FIP Monde"),
    RF("fipnouveautes", "FIP Nouveautés"),
    RF("fipreggae", "FIP Reggae"),
    RF("fipelectro", "FIP Électro"),
    RF("fipmetal", "FIP Metal"),
    RF("fippop", "FIP Pop"),
    RF("fiphiphop", "FIP Hip-Hop"),
    RF("fipsacrefrancais", "FIP Sacré français"),
    RF("francemusique", "France Musique"),
    RF("francemusiqueeasyclassique", "Classique Easy"),
    RF("francemusiqueclassiqueplus", "Classique Plus"),
    RF("francemusiqueconcertsradiofrance", "Concerts Radio France"),
    RF("francemusiqueocoramonde", "Ocora Monde"),
    RF("francemusiquelajazz", "La Jazz"),
    RF("francemusiquelacontemporaine", "La Contemporaine"),
    RF("francemusiquebaroque", "La Baroque"),
    RF("francemusiqueopera", "Opéra"),
    RF("franceinter", "France Inter"),
    RF("franceculture", "France Culture"),
    RF("franceinfo", "franceinfo"),
    RF("mouv", "Mouv'"),
    /* le flux AAC de KEXP commence par une courte annonce publicitaire inseree par leur service ; NTS : MP3 256 sans autre debit */
    {"kexp", "KEXP", RGRP_KEXP, -1, {"https://kexp.streamguys1.com/kexp160.aac", "https://kexp-mp3-128.streamguys1.com/kexp128.mp3", "https://kexp.streamguys1.com/kexp64.aac"},
     {"AAC 160", "MP3 128", "AAC 64"}},
    {"nts1", "NTS 1", RGRP_NTS, -1, {"https://stream-relay-geo.ntslive.net/stream", NULL, NULL}, {"MP3 256", NULL, NULL}},
    {"nts2", "NTS 2", RGRP_NTS, -1, {"https://stream-relay-geo.ntslive.net/stream2", NULL, NULL}, {"MP3 256", NULL, NULL}},
};
#define NST ((int)(sizeof ST / sizeof ST[0]))

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static int fav[RADIO_FAV_MAX], nfav;

/* ------------------------------------------------------------------ stations */
typedef struct { char id[44], name[80], url[300], codec[8], qual[16]; int bitrate, used; station_t st; } ext_t;
static ext_t X[RADIO_EXT_MAX];
static int xnext;                                 /* prochaine place a essayer */

static ext_t *ext_of(int i) { return i >= NST && i < NST + RADIO_EXT_MAX && X[i - NST].used ? &X[i - NST] : NULL; }
int radio_n(void) { return NST; }
const station_t *radio_station(int i)
{
    if (i >= 0 && i < NST) return &ST[i];
    ext_t *e = ext_of(i);
    return e ? &e->st : NULL;
}
int radio_find(const char *id)
{
    for (int i = 0; i < NST; i++) if (!strcmp(ST[i].id, id)) return i;
    for (int k = 0; k < RADIO_EXT_MAX; k++) if (X[k].used && !strcmp(X[k].id, id)) return NST + k;
    return -1;
}
const char *radio_group_name(int g)
{
    return g == RGRP_PARADISE ? "Radio Paradise" : g == RGRP_FRANCE ? "Radio France" : g == RGRP_KEXP ? "KEXP" : g == RGRP_NTS ? "NTS" : "Radio Browser";
}
static int fav_pos(int i)
{
    for (int k = 0; k < nfav; k++) if (fav[k] == i) return k;
    return -1;
}
/* copie bornee sans couper un caractere UTF-8 ; tabulations et retours a la ligne separent les champs des fichiers */
static void field(char *d, size_t n, const char *s)
{
    snprintf(d, n, "%s", s);
    if (strlen(s) >= n) {
        size_t l = strlen(d), k = l ? l - 1 : 0;
        while (k && ((unsigned char)d[k] & 0xc0) == 0x80) k--;
        unsigned char c = (unsigned char)d[k];
        size_t need = c < 0x80 ? 1 : (c & 0xe0) == 0xc0 ? 2 : (c & 0xf0) == 0xe0 ? 3 : 4;
        if (k + need > l) d[k] = 0;
    }
    for (char *p = d; *p; p++) if ((unsigned char)*p < ' ') *p = ' ';
}
static int split_tabs(char *l, char **f, int max)
{
    int n = 0;
    l[strcspn(l, "\r\n")] = 0;
    while (n < max) {
        f[n++] = l;
        if (!(l = strchr(l, '\t'))) break;
        *l++ = 0;
    }
    return n;
}
static int ext_add(const char *id, const char *name, const char *url, const char *codec, int bitrate, int playing)   /* verrou tenu */
{
    int at = -1;
    for (int k = 0; k < RADIO_EXT_MAX; k++) if (X[k].used && !strcmp(X[k].id, id)) at = k;
    if (at >= 0 && NST + at == playing) return playing;
    for (int t = 0; at < 0 && t < RADIO_EXT_MAX; t++) {
        int k = (xnext + t) % RADIO_EXT_MAX;
        if (X[k].used && (fav_pos(NST + k) >= 0 || NST + k == playing)) continue;
        at = k;
        xnext = (k + 1) % RADIO_EXT_MAX;
    }
    if (at < 0) return -1;
    ext_t *e = &X[at];
    e->used = 0;
    field(e->id, sizeof e->id, id);
    field(e->name, sizeof e->name, name);
    field(e->url, sizeof e->url, url);
    field(e->codec, sizeof e->codec, codec);
    e->bitrate = bitrate;
    memcpy(e->qual, e->codec, sizeof e->codec);             /* « MP3 128 », « FLAC » */
    size_t ql = strlen(e->qual);
    if (strcasecmp(e->codec, "FLAC") && bitrate > 0) snprintf(e->qual + ql, sizeof e->qual - ql, " %d", bitrate);
    e->st = (station_t){e->id, e->name, RGRP_OTHER, -1, {e->url, NULL, NULL}, {e->qual, NULL, NULL}};
    e->used = 1;
    return NST + at;
}
int radio_add_external(const char *uuid, const char *name, const char *url, const char *codec, int bitrate, int playing)
{
    char id[44];
    if (!*uuid || strncasecmp(url, "http", 4)) return -1;
    snprintf(id, sizeof id, "rb-%s", uuid);
    pthread_mutex_lock(&mx);
    int r = ext_add(id, name, url, codec, bitrate, playing);
    pthread_mutex_unlock(&mx);
    return r;
}
/* une ligne d'un fichier (favoris, derniere station) : le numero de la station, -1 si illisible */
static int station_line(char *l)                   /* verrou tenu */
{
    char *f[5];
    int n = split_tabs(l, f, 5);
    if (n == 5 && !strncmp(f[0], "rb-", 3) && !strncasecmp(f[2], "http", 4))
        return ext_add(f[0], f[1], f[2], f[3], atoi(f[4]), -1);
    return radio_find(f[0]);
}
static void write_line(FILE *f, int i)
{
    ext_t *e = ext_of(i);
    if (e) fprintf(f, "%s\t%s\t%s\t%s\t%d\n", e->id, e->name, e->url, e->codec, e->bitrate);
    else if (i >= 0 && i < NST) fprintf(f, "%s\n", ST[i].id);
}
void radio_last_set(int i)
{
    pthread_mutex_lock(&mx);
    if (!radio_station(i)) unlink(LAST_FILE);
    else {
        FILE *f = fopen(LAST_FILE ".tmp", "w");
        if (f) { write_line(f, i); if (fclose(f) == 0) rename(LAST_FILE ".tmp", LAST_FILE); }
    }
    pthread_mutex_unlock(&mx);
}
int radio_last_get(void)
{
    char l[512];
    int r = -1;
    FILE *f = fopen(LAST_FILE, "r");
    if (!f) return -1;
    if (fgets(l, sizeof l, f)) {
        pthread_mutex_lock(&mx);
        r = station_line(l);
        pthread_mutex_unlock(&mx);
    }
    fclose(f);
    return r;
}

/* ------------------------------------------------------------------ favoris */
static void fav_save(void)                       /* verrou tenu */
{
    FILE *f = fopen(FAV_FILE ".tmp", "w");
    if (!f) return;
    for (int k = 0; k < nfav; k++) write_line(f, fav[k]);
    if (fclose(f) == 0) rename(FAV_FILE ".tmp", FAV_FILE);
}
void radio_init(void)
{
    pthread_mutex_lock(&mx);
    nfav = 0;
    FILE *f = fopen(FAV_FILE, "r");
    if (f) {
        char l[512];
        while (fgets(l, sizeof l, f)) {
            int i = station_line(l);
            if (i >= 0 && nfav < RADIO_FAV_MAX && fav_pos(i) < 0) fav[nfav++] = i;
        }
        fclose(f);
    } else {                                      /* premier lancement */
        fav[nfav++] = radio_find("rp-main");
        fav[nfav++] = radio_find("fip");
    }
    pthread_mutex_unlock(&mx);
}
static unsigned hide;                             /* sources masquees (radio.h) */
void radio_hidden_set(unsigned mask) { pthread_mutex_lock(&mx); hide = mask; pthread_mutex_unlock(&mx); }
unsigned radio_hidden(void) { return hide; }
static int shown(int i)                           /* favori a montrer : une station de l'annuaire l'est toujours */
{
    const station_t *x = radio_station(i);
    return x && (x->group == RGRP_OTHER || !(hide >> x->group & 1));
}
static int favs_shown(int *out, int max)          /* mx deja pris */
{
    int n = 0;
    for (int k = 0; k < nfav && n < max; k++) if (shown(fav[k])) out[n++] = fav[k];
    return n;
}
int radio_favs(int *out, int max)
{
    pthread_mutex_lock(&mx);
    int n = favs_shown(out, max);
    pthread_mutex_unlock(&mx);
    return n;
}
int radio_is_fav(int i)
{
    pthread_mutex_lock(&mx);
    int r = fav_pos(i) >= 0;
    pthread_mutex_unlock(&mx);
    return r;
}
int radio_fav_add(int i)
{
    int r = 0;
    pthread_mutex_lock(&mx);
    if (fav_pos(i) < 0) {
        if (nfav < RADIO_FAV_MAX) { fav[nfav++] = i; fav_save(); }
        else r = -1;
    }
    pthread_mutex_unlock(&mx);
    return r;
}
void radio_fav_remove(int i)
{
    pthread_mutex_lock(&mx);
    int k = fav_pos(i);
    if (k >= 0) { memmove(fav + k, fav + k + 1, sizeof(int) * (nfav - k - 1)); nfav--; fav_save(); }
    pthread_mutex_unlock(&mx);
}
void radio_fav_move(int i, int delta)
{
    pthread_mutex_lock(&mx);
    int k = fav_pos(i), to = k + delta;
    while (to >= 0 && to < nfav && !shown(fav[to])) to += delta;      /* par-dessus les favoris masques */
    if (k >= 0 && to >= 0 && to < nfav) { int t = fav[k]; fav[k] = fav[to]; fav[to] = t; fav_save(); }
    pthread_mutex_unlock(&mx);
}
int radio_step(int cur, int delta)
{
    pthread_mutex_lock(&mx);
    int r = cur, v[RADIO_FAV_MAX], n = favs_shown(v, RADIO_FAV_MAX), k = -1;
    for (int i = 0; i < n; i++) if (v[i] == cur) k = i;
    if (n) r = k < 0 ? v[delta > 0 ? 0 : n - 1] : v[((k + delta) % n + n) % n];
    pthread_mutex_unlock(&mx);
    return r;
}

/* ------------------------------------------------------------------ logos, pochettes, titres en cours : un fil */
#define NP_MAX 12                                 /* les chaines Radio Paradise sont en tete de ST */
static pthread_cond_t lcv = PTHREAD_COND_INITIALIZER;
static int lq[64], lqn, lstarted;
static double lfail[NST];                         /* dernier echec : pas de nouvel essai avant une minute */
static volatile unsigned lrev;
static char art_want[200], art_done[200];
static struct { double until; int want; char text[200]; } np[NP_MAX];

unsigned radio_logo_rev(void) { return lrev; }
void radio_logo_clear(void)                       /* logos telecharges (Radio Paradise) : ils reviennent a la demande */
{
    DIR *d = opendir(LOGO_DIR);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[200];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, LOGO_DIR "/%s", e->d_name);
        unlink(p);
    }
    if (d) closedir(d);
    memset(lfail, 0, sizeof lfail);
    lrev++;
}
static int sized(const char *path, time_t *mtime)
{
    struct stat sb;
    if (stat(path, &sb) || sb.st_size != LOGO_BYTES) return 0;
    if (mtime) *mtime = sb.st_mtime;
    return 1;
}
void radio_logo_file(int i, char *out, size_t n)
{
    const station_t *x = radio_station(i);
    const char *id = x ? x->id : "x";
    snprintf(out, n, SD_CACHE "/%s.rgb", id);
    if (!sized(out, NULL)) snprintf(out, n, LOGO_DIR "/%s.rgb", id);
}
static int sd_logo(int i, char *out, size_t n, time_t *mtime)
{
    static const char *const ext[] = {"jpg", "png", "jpeg"};
    for (int k = 0; k < 6; k++) {
        struct stat sb;
        snprintf(out, n, "%s/%s.%s", k < 3 ? SD_LOGOS : SD_HIDDEN, ST[i].id, ext[k % 3]);
        if (!stat(out, &sb) && sb.st_size > 0 && sb.st_size < (2 << 20)) { *mtime = sb.st_mtime; return 1; }
    }
    return 0;
}
static int save_rgb(const char *dst, const uint16_t *px)
{
    char tmp[220];
    snprintf(tmp, sizeof tmp, "%s.tmp", dst);
    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    int ok = fwrite(px, 1, LOGO_BYTES, f) == LOGO_BYTES;
    if (fclose(f) == 0 && ok && rename(tmp, dst) == 0) return 0;
    unlink(tmp);
    return -1;
}
static unsigned char *fetch(const char *url, size_t max, size_t *len)
{
    webcancel_t c;
    web_cancel_init(&c);
    return web_get(url, max, len, &c);
}
static void make_logo(int i)
{
    char dst[160], src[200];
    time_t sdm = 0, have = 0;
    unsigned char *img = NULL;
    size_t len = 0;
    if (sd_logo(i, src, sizeof src, &sdm)) {
        snprintf(dst, sizeof dst, SD_CACHE "/%s.rgb", ST[i].id);
        if (sized(dst, &have) && have >= sdm) return;
        mkdir(SD_HIDDEN, 0755);
        mkdir(SD_CACHE, 0755);
        FILE *f = fopen(src, "rb");
        if (f) {
            img = malloc(2 << 20);
            if (img) len = fread(img, 1, 2 << 20, f);
            fclose(f);
        }
    } else {
        snprintf(dst, sizeof dst, LOGO_DIR "/%s.rgb", ST[i].id);
        if (ST[i].rpchan < 0 || sized(dst, NULL)) return;
        if (lfail[i] && mono() - lfail[i] < 60.0) return;
        mkdir(LOGO_DIR, 0755);
        char url[160];
        snprintf(url, sizeof url, "https://img.radioparadise.com/channels/0/%d/cover_512x512/0.jpg", ST[i].rpchan);
        img = fetch(url, 512 * 1024, &len);
        if (!img) lfail[i] = mono();
    }
    uint16_t *px = img && len ? cover_decode(img, len, RADIO_LOGO_PX) : NULL;
    free(img);
    if (px && !save_rgb(dst, px)) lrev++;
    free(px);
}
static void make_art(const char *url)
{
    size_t len = 0;
    unsigned char *img = fetch(url, 512 * 1024, &len);
    uint16_t *px = img && len ? cover_decode(img, len, RADIO_LOGO_PX) : NULL;
    free(img);
    if (!px) return;
    pthread_mutex_lock(&mx);
    art_done[0] = 0;                              /* le fichier change : plus valable jusqu'a la fin de l'ecriture */
    pthread_mutex_unlock(&mx);
    if (!save_rgb(ART_FILE, px)) {
        pthread_mutex_lock(&mx);
        snprintf(art_done, sizeof art_done, "%s", url);
        pthread_mutex_unlock(&mx);
        lrev++;
    }
    free(px);
}
static void make_np(int i)
{
    char url[120], artist[100] = "", title[100] = "";
    snprintf(url, sizeof url, "https://api.radioparadise.com/api/now_playing?chan=%d", ST[i].rpchan);
    unsigned char *b = fetch(url, 16 * 1024, NULL);
    long left = 0;
    if (b) {
        js_str((const char *)b, "artist", artist, sizeof artist);
        js_str((const char *)b, "title", title, sizeof title);
        left = js_int((const char *)b, "time", 0);        /* secondes avant le titre suivant */
        free(b);
    }
    pthread_mutex_lock(&mx);
    if (title[0]) {
        snprintf(np[i].text, sizeof np[i].text, "%s%s%s", artist, artist[0] ? " - " : "", title);
        np[i].until = mono() + (left < 20 ? 20 : left > 900 ? 900 : left);
    } else {
        np[i].text[0] = 0;
        np[i].until = mono() + 60;
    }
    pthread_mutex_unlock(&mx);
    lrev++;
}
static void *worker(void *a)
{
    (void)a;
    if (nice(10)) {}
    for (;;) {
        char art[200] = "";
        int logo = -1, npi = -1;
        pthread_mutex_lock(&mx);
        for (;;) {
            if (art_want[0]) { snprintf(art, sizeof art, "%s", art_want); art_want[0] = 0; break; }
            if (lqn) { logo = lq[0]; memmove(lq, lq + 1, sizeof(int) * --lqn); break; }
            for (int i = 0; i < NP_MAX && npi < 0; i++) if (np[i].want) { np[i].want = 0; npi = i; }
            if (npi >= 0) break;
            pthread_cond_wait(&lcv, &mx);
        }
        pthread_mutex_unlock(&mx);
        if (art[0]) make_art(art);
        else if (logo >= 0) make_logo(logo);
        else make_np(npi);
    }
    return NULL;
}
static void wake(void)                            /* verrou tenu */
{
    if (!lstarted) {
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&at, 256 * 1024);
        lstarted = pthread_create(&t, &at, worker, NULL) == 0;
        pthread_attr_destroy(&at);
    }
    pthread_cond_signal(&lcv);
}
void radio_logo_request(int i)
{
    if (i < 0 || i >= NST) return;
    pthread_mutex_lock(&mx);
    int dup = 0;
    for (int k = 0; k < lqn; k++) if (lq[k] == i) dup = 1;
    if (!dup && lqn < 64) lq[lqn++] = i;
    wake();
    pthread_mutex_unlock(&mx);
}
const char *radio_art_file(void) { return ART_FILE; }
static int host_is(const char *h, size_t hl, const char *dom)      /* h (longueur hl) est dom ou un sous-domaine */
{
    size_t dl = strlen(dom);
    return hl == dl ? !strncmp(h, dom, dl) : hl > dl && h[hl - dl - 1] == '.' && !strncmp(h + hl - dl, dom, dl);
}
static int art_host_ok(const char *url)
{
    if (strncmp(url, "https://", 8)) return 0;
    const char *h = url + 8;
    size_t hl = strcspn(h, "/?#:");
    return (hl == 20 && !strncmp(h, "img.radioparadise.com", 20)) || host_is(h, hl, "coverartarchive.org") || host_is(h, hl, "archive.org") ||
           host_is(h, hl, "ntslive.co.uk");
}
void radio_art_request(const char *url)
{
    /* l'adresse vient du flux ou d'une API : on ne suit que les serveurs d'images connus (Radio Paradise, pochettes de KEXP, emissions de NTS) */
    if (!art_host_ok(url)) return;
    pthread_mutex_lock(&mx);
    if (strcmp(art_done, url)) { snprintf(art_want, sizeof art_want, "%s", url); wake(); }
    pthread_mutex_unlock(&mx);
}
int radio_art_ready(const char *url)
{
    pthread_mutex_lock(&mx);
    int r = url[0] && !strcmp(art_done, url);
    pthread_mutex_unlock(&mx);
    return r;
}
void radio_np_refresh(int i)
{
    if (i < 0 || i >= NP_MAX || i >= NST || ST[i].rpchan < 0) return;
    pthread_mutex_lock(&mx);
    if (!np[i].want && mono() >= np[i].until) {
        np[i].until = mono() + 20;                /* pas de seconde demande pendant la premiere */
        np[i].want = 1;
        wake();
    }
    pthread_mutex_unlock(&mx);
}
int radio_np_text(int i, char *out, size_t n)
{
    int r = 0;
    pthread_mutex_lock(&mx);
    if (i >= 0 && i < NP_MAX && np[i].text[0] && mono() < np[i].until + 30) { snprintf(out, n, "%s", np[i].text); r = 1; }
    pthread_mutex_unlock(&mx);
    return r;
}

/* ------------------------------------------------------------------ titre en cours de KEXP et NTS (API, sans metadonnees dans le flux) */
static pthread_cond_t mcv = PTHREAD_COND_INITIALIZER;
static struct { int st, started; double next; char text[200], art[160]; unsigned rev; } mt = {.st = -1};
static void meta_fetch(int st, char *text, char *art)         /* text : « Artiste - Titre » (KEXP) ou nom de l'emission (NTS) */
{
    const char *id = ST[st].id;
    if (!strcmp(id, "kexp")) {
        unsigned char *b = fetch("https://api.kexp.org/v2/plays/?limit=1", 32 * 1024, NULL);
        const char *r = b ? js_find((const char *)b, "results") : NULL, *p = r ? js_first(r) : NULL;
        if (p) {
            char artist[100] = "", song[100] = "";
            js_str(p, "artist", artist, sizeof artist);
            js_str(p, "song", song, sizeof song);
            if (song[0]) {                                    /* entre deux morceaux (« airbreak ») : rien */
                snprintf(text, 200, "%s%s%s", artist, artist[0] ? " - " : "", song);
                js_str(p, "thumbnail_uri", art, 160);
            }
        }
        free(b);
    } else {
        unsigned char *b = fetch("https://www.nts.live/api/v2/live", 96 * 1024, NULL);
        const char *r = b ? js_find((const char *)b, "results") : NULL;
        for (const char *p = r ? js_first(r) : NULL; p; p = js_next(p)) {
            char ch[8] = "";
            js_str(p, "channel_name", ch, sizeof ch);
            if (strcmp(ch, id + 3)) continue;                  /* « nts1 » -> chaine « 1 » */
            const char *now = js_find(p, "now"), *e = now ? js_find(now, "embeds") : NULL, *d = e ? js_find(e, "details") : NULL;
            const char *m = d ? js_find(d, "media") : NULL;
            if (now) js_str(now, "broadcast_title", text, 200);
            if (m) js_str(m, "picture_small", art, 160);
            break;
        }
        free(b);
    }
}
static void *meta_worker(void *a)
{
    (void)a;
    if (nice(10)) {}
    pthread_mutex_lock(&mx);
    for (;;) {
        while (mt.st < 0) pthread_cond_wait(&mcv, &mx);
        double wait = mt.next - mono();
        if (wait > 0) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += (time_t)wait + 1;
            pthread_cond_timedwait(&mcv, &mx, &ts);
            continue;
        }
        int st = mt.st;
        mt.next = mono() + 20;
        pthread_mutex_unlock(&mx);
        char text[200] = "", art[160] = "";
        meta_fetch(st, text, art);
        pthread_mutex_lock(&mx);
        if (mt.st == st && (strcmp(text, mt.text) || strcmp(art, mt.art))) {
            snprintf(mt.text, sizeof mt.text, "%s", text);
            snprintf(mt.art, sizeof mt.art, "%s", art);
            mt.rev++;
        }
    }
    return NULL;
}
void radio_meta_want(int i)
{
    const station_t *x = i >= 0 && i < NST ? &ST[i] : NULL;
    int want = x && (x->group == RGRP_KEXP || x->group == RGRP_NTS) ? i : -1;
    pthread_mutex_lock(&mx);
    if (want != mt.st) {
        mt.st = want;
        mt.next = 0;
        if (mt.text[0] || mt.art[0]) mt.rev++;
        mt.text[0] = mt.art[0] = 0;
    }
    if (want >= 0 && !mt.started) {
        pthread_t t;
        pthread_attr_t at;
        pthread_attr_init(&at);
        pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
        pthread_attr_setstacksize(&at, 256 * 1024);
        mt.started = pthread_create(&t, &at, meta_worker, NULL) == 0;
        pthread_attr_destroy(&at);
    }
    pthread_cond_signal(&mcv);
    pthread_mutex_unlock(&mx);
}
int radio_meta_get(int i, char *title, size_t n, char *art, size_t an, unsigned *rev)
{
    pthread_mutex_lock(&mx);
    int r = mt.st >= 0 && mt.st == i;
    if (r) { snprintf(title, n, "%s", mt.text); snprintf(art, an, "%s", mt.art); *rev = mt.rev; }
    pthread_mutex_unlock(&mx);
    return r;
}

/* ------------------------------------------------------------------ titres entendus et « Reperes » (fil interface) */
static rtitle_t hist[HIST_MAX];
static int hist_n, hist_head;                     /* hist_head : prochaine case */
static rtitle_t *liked;                           /* dans l'ordre du fichier : le plus ancien d'abord */
static int liked_n;

static void title_fill(rtitle_t *t, int station, const char *artist, const char *title)
{
    const station_t *x = radio_station(station);
    memset(t, 0, sizeof *t);
    t->at = (long)time(NULL);
    field(t->sid, sizeof t->sid, x ? x->id : "");
    field(t->station, sizeof t->station, x ? x->name : "");
    field(t->artist, sizeof t->artist, artist);
    field(t->title, sizeof t->title, title);
}
static int same_song(const rtitle_t *t, const char *artist, const char *title)
{
    char a[sizeof t->artist], s[sizeof t->title];
    field(a, sizeof a, artist);
    field(s, sizeof s, title);
    return !strcmp(t->artist, a) && !strcmp(t->title, s);
}
void radio_hist_add(int station, const char *artist, const char *title)
{
    const station_t *x = radio_station(station);
    if (!x || !title[0]) return;
    if (hist_n) {                                 /* reconnexion : le meme titre revient, on ne le note qu'une fois */
        const rtitle_t *p = &hist[(hist_head + HIST_MAX - 1) % HIST_MAX];
        if (!strcmp(p->sid, x->id) && same_song(p, artist, title)) return;
    }
    title_fill(&hist[hist_head], station, artist, title);
    hist_head = (hist_head + 1) % HIST_MAX;
    if (hist_n < HIST_MAX) hist_n++;
}
int radio_hist(int station, rtitle_t *out, int max)
{
    const station_t *x = radio_station(station);
    int n = 0;
    for (int k = 0; x && k < hist_n && n < max; k++) {
        const rtitle_t *t = &hist[(hist_head + HIST_MAX - 1 - k) % HIST_MAX];
        if (!strcmp(t->sid, x->id)) out[n++] = *t;
    }
    return n;
}
static void liked_load(void)
{
    if (liked) return;
    liked = calloc(LIKED_MAX, sizeof *liked);
    if (!liked) return;
    FILE *f = fopen(LIKED_FILE, "r");
    if (!f) return;
    char l[512];
    while (liked_n < LIKED_MAX && fgets(l, sizeof l, f)) {
        char *v[5];
        if (split_tabs(l, v, 5) != 5) continue;
        rtitle_t *t = &liked[liked_n++];
        t->at = atol(v[0]);
        field(t->sid, sizeof t->sid, v[1]);
        field(t->station, sizeof t->station, v[2]);
        field(t->artist, sizeof t->artist, v[3]);
        field(t->title, sizeof t->title, v[4]);
    }
    fclose(f);
}
static int liked_save(void)
{
    FILE *f = fopen(LIKED_FILE ".tmp", "w");
    if (!f) return -1;
    for (int i = 0; i < liked_n; i++)
        fprintf(f, "%ld\t%s\t%s\t%s\t%s\n", liked[i].at, liked[i].sid, liked[i].station, liked[i].artist, liked[i].title);
    return fclose(f) == 0 && rename(LIKED_FILE ".tmp", LIKED_FILE) == 0 ? 0 : -1;
}
static int liked_find(const char *artist, const char *title)
{
    liked_load();
    for (int i = liked_n - 1; liked && i >= 0; i--) if (same_song(&liked[i], artist, title)) return i;
    return -1;
}
static void liked_drop(int i)
{
    memmove(liked + i, liked + i + 1, sizeof *liked * (size_t)(liked_n - i - 1));
    liked_n--;
}
int radio_is_liked(const char *artist, const char *title) { return title[0] && liked_find(artist, title) >= 0; }
int radio_like_toggle(int station, const char *artist, const char *title)
{
    if (!title[0]) return -1;
    int i = liked_find(artist, title), r = 0;
    if (!liked) return -1;
    if (i >= 0) liked_drop(i);
    else {
        if (liked_n == LIKED_MAX) liked_drop(0);
        title_fill(&liked[liked_n++], station, artist, title);
        r = 1;
    }
    return liked_save() ? -1 : r;
}
int radio_liked_n(void) { liked_load(); return liked_n; }
int radio_liked_get(int k, rtitle_t *out)
{
    liked_load();
    if (k < 0 || k >= liked_n) return 0;
    *out = liked[liked_n - 1 - k];
    return 1;
}
void radio_liked_remove(int k)
{
    liked_load();
    if (k < 0 || k >= liked_n) return;
    liked_drop(liked_n - 1 - k);
    liked_save();
}
