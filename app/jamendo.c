/* jamendo.c : voir jamendo.h. Parametres verifies dans la documentation v3.0 et contre le service le 2026-12-08.
 * Le service repond parfois « Internal Error » a une demande juste : chaque demande est retentee. Certaines
 * combinaisons echouent durablement (albums tries par popularity_month, nouveautes sans bornes de dates) : les
 * requetes ci-dessous sont celles qui ont repondu. Le champ « waveform » grossit les reponses (4 Ko par titre). */
#define _GNU_SOURCE
#include "jamendo.h"
#include "web.h"
#include "json.h"
#include "subsonic.h"
#include "i18n.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>
#include <pthread.h>
#include <time.h>
#include <sys/stat.h>

#define API "https://api.jamendo.com/v3.0/"
#define AU_API "https://api.audius.co/v1/"
#define AU_APP "portable-player"        /* nom d'application demande par Audius : generique */
#define AU_BATCH 30                      /* titres demandes d'un coup (une reponse pese environ 7 Ko par titre) */
#define IMG_DIR "/tmp/hibyui_jm"
#define ART_FILE IMG_DIR "/art.rgb"
#define NPAGES 6
#define TRIES 4
#define DOC_MAX (1200 * 1024)
#define NV_DOC_MAX (3 * 1024 * 1024)      /* tous les artistes, une longue playlist : serveur personnel */

static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static char client_id[40];

/* ------------------------------------------------------------------ identifiant */
int jm_has_key(void)
{
    pthread_mutex_lock(&mx);
    if (!client_id[0]) {
        FILE *f = fopen(DATA_DIR "/online.conf", "r");
        char l[128];
        while (f && fgets(l, sizeof l, f)) {
            if (strncmp(l, "jamendo_client_id=", 18)) continue;
            char *v = l + 18;
            size_t n = strspn(v, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ");
            if (n && n < sizeof client_id) { memcpy(client_id, v, n); client_id[n] = 0; }
        }
        if (f) fclose(f);
    }
    int r = client_id[0] != 0;
    pthread_mutex_unlock(&mx);
    return r;
}
void jm_key_reload(void)
{
    pthread_mutex_lock(&mx);
    client_id[0] = 0;
    pthread_mutex_unlock(&mx);
}
int jm_file_url(const char *track_id, int mp3, int download, char *out, size_t n)
{
    size_t l = strlen(track_id);
    if (!jm_has_key() || !l || l > 12 || strspn(track_id, "0123456789") != l) return -1;
    return snprintf(out, n, API "tracks/file/?client_id=%s&id=%s&audioformat=%s&action=%s", client_id, track_id,
                    mp3 ? "mp32" : "flac", download ? "download" : "stream") < (int)n ? 0 : -1;
}

int au_stream_url(const char *track_id, char *out, size_t n)
{
    size_t l = strlen(track_id);
    if (!l || l > 16 || strspn(track_id, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != l) return -1;
    return snprintf(out, n, AU_API "tracks/%s/stream?app_name=" AU_APP, track_id) < (int)n ? 0 : -1;
}

static void spawn(void *(*fn)(void *), int *started)          /* mx tenu */
{
    if (*started) return;
    pthread_t t;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&at, 256 * 1024);
    *started = pthread_create(&t, &at, fn, NULL) == 0;
    pthread_attr_destroy(&at);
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

/* ------------------------------------------------------------------ lecture des reponses */
static void unentity(char *s)                        /* certains noms arrivent avec des entites HTML */
{
    static const struct { const char *e; char c; } T[] = {{"&amp;", '&'}, {"&quot;", '"'}, {"&#039;", '\''}, {"&#39;", '\''}, {"&lt;", '<'}, {"&gt;", '>'}};
    char *w = s;
    for (const char *r = s; *r;) {
        unsigned k = 0;
        if (*r == '&')
            for (; k < sizeof T / sizeof T[0]; k++)
                if (!strncmp(r, T[k].e, strlen(T[k].e))) break;
        if (*r == '&' && k < sizeof T / sizeof T[0]) { *w++ = T[k].c; r += strlen(T[k].e); }
        else *w++ = *r++;
    }
    *w = 0;
}
static void text(const char *o, const char *key, char *out, size_t n)
{
    js_str(o, key, out, n);
    unentity(out);
}
static uint32_t number(const char *o, const char *key)
{
    long v = js_int(o, key, 0);
    return v > 0 ? (uint32_t)v : 0;
}

typedef struct { char path[52], title[128], artist[96], album[96], cover[160], page[64]; } tstr_t;
typedef struct { tstr_t *s; otrack_t *v; int n; } tlist_t;

static void add_track(tlist_t *l, const char *o, const char *artist, const char *album)
{
    uint32_t id = number(o, "id");
    if (!id || l->n >= JM_MAX) return;
    tstr_t *s = &l->s[l->n];
    otrack_t *t = &l->v[l->n];
    memset(s, 0, sizeof *s);
    memset(t, 0, sizeof *t);
    snprintf(s->path, sizeof s->path, "jm:%u", id);
    text(o, "name", s->title, sizeof s->title);
    text(o, "artist_name", s->artist, sizeof s->artist);
    if (!s->artist[0] && artist) snprintf(s->artist, sizeof s->artist, "%s", artist);
    text(o, "album_name", s->album, sizeof s->album);
    if (!s->album[0] && album) snprintf(s->album, sizeof s->album, "%s", album);
    js_str(o, "album_image", s->cover, sizeof s->cover);
    if (!s->cover[0]) js_str(o, "image", s->cover, sizeof s->cover);
    snprintf(s->page, sizeof s->page, "https://www.jamendo.com/track/%u", id);
    char date[16];
    js_str(o, "releasedate", date, sizeof date);
    t->dur_ms = number(o, "duration") * 1000;
    t->album_id = number(o, "album_id");
    t->trackno = (int)number(o, "position");
    t->year = atoi(date);
    t->flags = js_int(o, "audiodownload_allowed", 0) ? TRF_DL : 0;
    t->path = s->path; t->title = s->title; t->artist = s->artist; t->album = s->album; t->cover = s->cover; t->page = s->page;
    l->n++;
}
/* Audius : « id » est un court identifiant en texte ; le genre tient lieu d'album (affiche, et lu par l'egaliseur magique) ;
 * la pochette (150 px) sert aux vignettes, la version 480 px a l'ecran de lecture ; pas de telechargement. */
/* les artistes d'Audius mettent des emojis et des symboles dans leurs noms : la police n'a pas ces signes (carre vide).
 * On les retire ; si rien ne reste (nom entierement en symboles), le texte d'origine est conserve. */
static void drop_symbols(char *s)
{
    char out[160];
    size_t j = 0, n = strlen(s);
    if (n >= sizeof out) return;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        size_t len = c < 0x80 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        unsigned cp = len == 1 ? c : len == 2 ? (unsigned)(c & 0x1f) : len == 3 ? (unsigned)(c & 0x0f) : 0;
        for (size_t k = 1; k < len && i + k < n; k++) cp = cp << 6 | ((unsigned char)s[i + k] & 0x3f);
        int bad = len == 4 || (cp >= 0x200b && cp <= 0x200f) || (cp >= 0x2060 && cp <= 0x206f) || (cp >= 0xfe00 && cp <= 0xfe0f) ||
                  (cp >= 0x2190 && cp <= 0x2bff) || cp >= 0xfff0;
        if (!bad) { memcpy(out + j, s + i, len); j += len; }
        i += len;
    }
    out[j] = 0;
    while (j && out[j - 1] == ' ') out[--j] = 0;
    const char *b = out + strspn(out, " ");
    if (*b) memcpy(s, b, strlen(b) + 1);
}
static void add_track_au(tlist_t *l, const char *o)
{
    char id[20];
    if (!js_str(o, "id", id, sizeof id) || !id[0] || l->n >= JM_MAX || strspn(id, "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") != strlen(id)) return;
    if (!js_int(o, "is_streamable", 1) || js_int(o, "is_delete", 0) || js_int(o, "is_stream_gated", 0)) return;
    const char *u = js_find(o, "user"), *art = js_find(o, "artwork");
    tstr_t *s = &l->s[l->n];
    otrack_t *t = &l->v[l->n];
    memset(s, 0, sizeof *s);
    memset(t, 0, sizeof *t);
    snprintf(s->path, sizeof s->path, "au:%s", id);
    text(o, "title", s->title, sizeof s->title);
    if (!s->title[0]) return;
    if (u) text(u, "name", s->artist, sizeof s->artist);
    text(o, "genre", s->album, sizeof s->album);
    drop_symbols(s->title); drop_symbols(s->artist); drop_symbols(s->album);
    if (art) js_str(art, "150x150", s->cover, sizeof s->cover);
    char perm[48], date[16];
    js_str(o, "permalink", perm, sizeof perm);
    if (perm[0] == '/') snprintf(s->page, sizeof s->page, "https://audius.co%s", perm);
    js_str(o, "release_date", date, sizeof date);
    t->dur_ms = number(o, "duration") * 1000;
    t->year = atoi(date);
    t->path = s->path; t->title = s->title; t->artist = s->artist; t->album = s->album; t->cover = s->cover; t->page = s->page;
    l->n++;
}
/* Les titres rendus avec une playlist n'ont ni nom d'album ni annee, et leur « position » est celle de la liste : on
 * redemande leurs fiches par paquets, en gardant l'ordre de la playlist. Sans reponse, la version courte sert. */
static void playlist_tracks(tlist_t *l, const char *tr, const char *key, webcancel_t *c)
{
    const char *o = js_first(tr);
    while (o && l->n < JM_MAX) {
        const char *brief[50];
        uint32_t ids[50];
        int n = 0;
        char url[800];
        int len = snprintf(url, sizeof url, API "tracks/?client_id=%s&format=json&imagesize=300&limit=50&id=", key);
        for (; o && n < 50 && l->n + n < JM_MAX; o = js_next(o)) {
            uint32_t id = number(o, "id");
            if (!id) continue;
            brief[n] = o;
            ids[n] = id;
            len += snprintf(url + len, sizeof url - (size_t)len, n ? "+%u" : "%u", id);
            n++;
        }
        if (!n) break;
        char *doc = NULL;
        const char *res = NULL;
        for (int t = 0; t < 2 && !res && !c->stop; t++) {
            free(doc);
            size_t got = 0;
            doc = (char *)web_get(url, DOC_MAX, &got, c);
            res = doc ? js_find(doc, "results") : NULL;
            if (res && !js_first(res)) res = NULL;
        }
        for (int i = 0; i < n; i++) {
            const char *full = NULL;
            for (const char *f = res ? js_first(res) : NULL; f && !full; f = js_next(f))
                if (number(f, "id") == ids[i]) full = f;
            int before = l->n;
            add_track(l, full ? full : brief[i], NULL, NULL);
            if (!full && l->n > before) l->v[before].trackno = 0;
        }
        free(doc);
    }
}
static int by_position(const void *a, const void *b)
{
    const otrack_t *x = a, *y = b;
    return x->trackno - y->trackno;
}

static void add_item(jitem_t *v, int *n, int kind, const char *o)
{
    if (*n >= JM_MAX) return;
    jitem_t *it = &v[*n];
    memset(it, 0, sizeof *it);
    it->id = number(o, "id");
    if (!it->id) return;
    text(o, "name", it->name, sizeof it->name);
    char date[16] = "";
    if (kind == JQ_ARTISTS) {
        js_str(o, "image", it->img, sizeof it->img);
        js_str(o, "joindate", date, sizeof date);
        if (date[0]) snprintf(it->sub, sizeof it->sub, tr("sur Jamendo depuis %.4s"), date);
    } else if (kind == JQ_PLAYLISTS) {
        char u[64];
        text(o, "user_name", u, sizeof u);
        if (u[0]) snprintf(it->sub, sizeof it->sub, tr("par %s"), u);
    } else {
        char a[56];
        text(o, "artist_name", a, sizeof a);
        js_str(o, "releasedate", date, sizeof date);
        js_str(o, "image", it->img, sizeof it->img);
        snprintf(it->sub, sizeof it->sub, "%s%s%.4s", a, date[0] ? " · " : "", date);
    }
    (*n)++;
}

/* ------------------------------------------------------------------ Navidrome (API Subsonic) */
/* comment lire le fichier, d'apres son extension : f FLAC, m MP3, o FFmpeg, t transcodage par le serveur (DSD...) */
static char nv_kind(const char *o)
{
    static const char *const FF[] = {"m4a", "mp4", "aac", "alac", "ogg", "oga", "opus", "wav", "wma", "aif", "aiff", "ape"};
    char s[8] = "";
    js_str(o, "suffix", s, sizeof s);
    if (!strcasecmp(s, "flac")) return js_int(o, "samplingRate", 0) > 192000 || js_int(o, "channelCount", 2) > 2 ? 't' : 'f';
    if (!strcasecmp(s, "mp3")) return 'm';
    for (unsigned k = 0; k < sizeof FF / sizeof *FF; k++) if (!strcasecmp(s, FF[k])) return 'o';
    return 't';
}
static void add_track_nv(tlist_t *l, const char *o)
{
    char id[44], cov[72], starred[8];
    if (l->n >= NV_TRACKS_MAX || !js_str(o, "id", id, sizeof id) || !nv_id_ok(id) || js_int(o, "isVideo", 0)) return;
    tstr_t *s = &l->s[l->n];
    otrack_t *t = &l->v[l->n];
    memset(s, 0, sizeof *s);
    memset(t, 0, sizeof *t);
    snprintf(s->path, sizeof s->path, "nv:%c:%s", nv_kind(o), id);
    js_str(o, "title", s->title, sizeof s->title);
    js_str(o, "artist", s->artist, sizeof s->artist);
    js_str(o, "album", s->album, sizeof s->album);
    if (js_str(o, "coverArt", cov, sizeof cov) && nv_id_ok(cov)) snprintf(s->cover, sizeof s->cover, "nv:%s", cov);
    t->dur_ms = number(o, "duration") * 1000;
    t->trackno = (int)number(o, "track");
    t->year = (int)number(o, "year");
    t->flags = TRF_DL | (js_str(o, "starred", starred, sizeof starred) && starred[0] ? TRF_STAR : 0);
    t->path = s->path; t->title = s->title; t->artist = s->artist; t->album = s->album; t->cover = s->cover; t->page = s->page;
    l->n++;
}
/* fiche d'un artiste, d'un album ou d'une playlist ; what : 'r' artiste, 'a' album, 'p' playlist */
static int add_item_nv(jitem_t *it, const char *o, char what)
{
    char id[44], cov[72];
    memset(it, 0, sizeof *it);
    if (!js_str(o, "id", id, sizeof id) || !nv_id_ok(id)) return 0;
    snprintf(it->sid, sizeof it->sid, "%s", id);
    js_str(o, "name", it->name, sizeof it->name);
    if (js_str(o, "coverArt", cov, sizeof cov) && nv_id_ok(cov)) snprintf(it->img, sizeof it->img, "nv:%s", cov);
    if (what == 'r') {
        long n = js_int(o, "albumCount", 0);
        if (n > 0) snprintf(it->sub, sizeof it->sub, "%s", trc(n, "%d album", "%d albums"));
    } else if (what == 'p') {
        long n = js_int(o, "songCount", 0);
        snprintf(it->sub, sizeof it->sub, "%s", trc(n, "%d titre", "%d titres"));
    } else {
        char a[56] = "";
        long y = js_int(o, "year", 0);
        js_str(o, "artist", a, sizeof a);
        if (y > 0) snprintf(it->sub, sizeof it->sub, "%s%s%ld", a, a[0] ? " · " : "", y);
        else snprintf(it->sub, sizeof it->sub, "%s", a);
    }
    return 1;
}
static int add_items_nv(jitem_t *v, int n, int max, const char *arr, char what, int *got)
{
    for (const char *o = arr ? js_first(arr) : NULL; o && n < max; o = js_next(o)) {
        if (add_item_nv(&v[n], o, what)) n++;
        if (got) (*got)++;
    }
    return n;
}
static int cmp_item_name(const void *a, const void *b) { return strcasecmp(((const jitem_t *)a)->name, ((const jitem_t *)b)->name); }
static int add_genres_nv(jitem_t *v, int max, const char *arr)        /* « value » : le nom ; rendus par ordre alphabetique */
{
    int n = 0;
    for (const char *o = arr ? js_first(arr) : NULL; o && n < max; o = js_next(o)) {
        jitem_t *it = &v[n];
        memset(it, 0, sizeof *it);
        if (!js_str(o, "value", it->name, sizeof it->name) || !it->name[0]) continue;
        long na = js_int(o, "albumCount", 0);
        if (na > 0) snprintf(it->sub, sizeof it->sub, "%s", trc(na, "%d album", "%d albums"));
        n++;
    }
    qsort(v, (size_t)n, sizeof *v, cmp_item_name);
    return n;
}
typedef struct { int kind, offset; const char *method, *key, *list; } nvq_t;
static const char *nv_arr(const char *resp, const char *key, const char *list)
{
    const char *b = js_find(resp, key);
    return b ? js_find(b, list) : NULL;
}
/* 0 : reponse exploitee (n elements, remplis dans it ou lib) ; -1 : a retenter ; -2 : compte refuse */
static int parse_nv(int kind, int offset, const char *doc, jitem_t **items, int *n, int *nart, int *nit, int *raw, int *more, lib_t **lib)
{
    const char *resp = js_find(doc, "subsonic-response");
    char st[12] = "";
    if (!resp || !js_str(resp, "status", st, sizeof st)) return -1;
    if (strcmp(st, "ok")) {
        const char *e = js_find(resp, "error");
        long code = e ? js_int(e, "code", 0) : 0;
        return code == 40 || code == 41 || code == 50 ? -2 : -1;
    }
    int got = 0;
    if (jq_is_tracks(kind)) {
        tlist_t l = {malloc(sizeof(tstr_t) * NV_TRACKS_MAX), malloc(sizeof(otrack_t) * NV_TRACKS_MAX), 0};
        if (!l.s || !l.v) { free(l.s); free(l.v); return -1; }
        const char *arr = kind == JQ_NV_ALBUM ? nv_arr(resp, "album", "song") : kind == JQ_NV_PLAYLIST ? nv_arr(resp, "playlist", "entry")
                        : kind == JQ_NV_STARRED ? nv_arr(resp, "starred2", "song") : nv_arr(resp, "searchResult3", "song");
        for (const char *o = arr ? js_first(arr) : NULL; o; o = js_next(o)) { add_track_nv(&l, o); got++; }
        if (kind == JQ_NV_SEARCH && !offset) {
            jitem_t *v = calloc(JM_SEARCH_ART + JM_SEARCH_ALB, sizeof *v);
            if (v) {
                int na = add_items_nv(v, 0, JM_SEARCH_ART, nv_arr(resp, "searchResult3", "artist"), 'r', NULL);
                int all = add_items_nv(v, na, na + JM_SEARCH_ALB, nv_arr(resp, "searchResult3", "album"), 'a', NULL);
                *items = v; *nart = na; *nit = all;
            }
        }
        *raw = got;
        *lib = l.n ? lib_online(l.v, l.n) : NULL;
        *n = *lib ? l.n : 0;
        free(l.s); free(l.v);
        *more = kind == JQ_NV_SEARCH && got == NV_SEARCH_BATCH && offset + got < NV_TRACKS_MAX;
        return 0;
    }
    jitem_t *v = malloc(sizeof *v * NV_ITEMS_MAX);
    if (!v) return -1;
    int m = 0;
    if (kind == JQ_NV_ARTISTS) {                     /* rangés par initiale */
        const char *idx = nv_arr(resp, "artists", "index");
        for (const char *i = idx ? js_first(idx) : NULL; i; i = js_next(i)) m = add_items_nv(v, m, NV_ITEMS_MAX, js_find(i, "artist"), 'r', &got);
    } else if (kind == JQ_NV_GENRES) got = m = add_genres_nv(v, NV_ITEMS_MAX, nv_arr(resp, "genres", "genre"));
    else if (kind == JQ_NV_ARTIST) m = add_items_nv(v, 0, NV_ITEMS_MAX, nv_arr(resp, "artist", "album"), 'a', &got);
    else if (kind == JQ_NV_PLAYLISTS) m = add_items_nv(v, 0, NV_ITEMS_MAX, nv_arr(resp, "playlists", "playlist"), 'p', &got);
    else m = add_items_nv(v, 0, NV_ITEMS_MAX, nv_arr(resp, "albumList2", "album"), 'a', &got);
    jitem_t *s = m ? realloc(v, sizeof *v * (size_t)m) : NULL;
    *items = s ? s : v;
    *n = m;
    *raw = got;
    *more = (kind == JQ_NV_ALBUMS || kind == JQ_NV_NEW || kind == JQ_NV_PLAYED || kind == JQ_NV_GENRE) && got == NV_ALB_BATCH && offset + got < NV_ITEMS_MAX;
    return 0;
}
static void make_url_nv(int kind, const char *tag, int offset, char *u, size_t n)
{
    char p[260] = "", q[200];
    const char *method = "getAlbumList2";
    u[0] = 0;
    switch (kind) {
    case JQ_NV_ARTISTS: method = "getArtists"; break;
    case JQ_NV_ARTIST: method = "getArtist"; break;
    case JQ_NV_ALBUM: method = "getAlbum"; break;
    case JQ_NV_PLAYLISTS: method = "getPlaylists"; break;
    case JQ_NV_PLAYLIST: method = "getPlaylist"; break;
    case JQ_NV_STARRED: method = "getStarred2"; break;
    case JQ_NV_GENRES: method = "getGenres"; break;
    case JQ_NV_GENRE:
        nv_encode(q, sizeof q, tag);
        snprintf(p, sizeof p, "type=byGenre&genre=%s&size=%d&offset=%d", q, NV_ALB_BATCH, offset);
        break;
    case JQ_NV_SEARCH:
        method = "search3";
        nv_encode(q, sizeof q, tag);
        snprintf(p, sizeof p, "query=%s&artistCount=%d&albumCount=%d&songCount=%d&songOffset=%d", q, offset ? 0 : JM_SEARCH_ART,
                 offset ? 0 : JM_SEARCH_ALB, NV_SEARCH_BATCH, offset);
        break;
    default:
        snprintf(p, sizeof p, "type=%s&size=%d&offset=%d", kind == JQ_NV_NEW ? "newest" : kind == JQ_NV_PLAYED ? "recent"
                 : kind == JQ_NV_RANDOM ? "random" : "alphabeticalByName", kind == JQ_NV_RANDOM ? 50 : NV_ALB_BATCH, offset);
    }
    if (kind == JQ_NV_ARTIST || kind == JQ_NV_ALBUM || kind == JQ_NV_PLAYLIST) {
        if (!nv_id_ok(tag)) return;
        snprintf(p, sizeof p, "id=%s", tag);
    }
    if (nv_url(u, n, method, p)) u[0] = 0;
}

/* ------------------------------------------------------------------ listes : fil de travail */
typedef struct { int kind; uint32_t id; char tag[JM_SEARCH_MAX + 1]; int offset; } job_t;
typedef struct { job_t j; int state, n, more, nart, nit, raw; lib_t *lib; jitem_t *it; } result_t;

static pthread_cond_t cv = PTHREAD_COND_INITIALIZER;
static job_t job;
static int job_pending, job_active, worker_started;
static unsigned gen;
static result_t done;
static int done_ready;
static webcancel_t cancel = {0, -1};

/* artistes et albums d'une recherche : ceux des titres recus dont le nom contient les mots demandes */
static void derive(result_t *r, const char *res, const char *query)
{
    jitem_t *v = calloc(JM_SEARCH_ART + JM_SEARCH_ALB, sizeof *v);
    if (!v) return;
    int na = 0, nb = 0;
    for (const char *o = js_first(res); o; o = js_next(o)) {
        char artist[96], album[96], img[128];
        uint32_t aid = number(o, "artist_id"), bid = number(o, "album_id");
        text(o, "artist_name", artist, sizeof artist);
        text(o, "album_name", album, sizeof album);
        js_str(o, "album_image", img, sizeof img);
        int by_artist = aid && lib_match(query, artist, NULL);
        if (by_artist && na < JM_SEARCH_ART) {
            int k = 0;
            while (k < na && v[k].id != aid) k++;
            if (k == na) {
                v[na].id = aid;
                snprintf(v[na].name, sizeof v[na].name, "%s", artist);
                snprintf(v[na].sub, sizeof v[na].sub, "Jamendo");
                snprintf(v[na].img, sizeof v[na].img, "%s", img);
                na++;
            }
        }
        if (bid && album[0] && (by_artist || lib_match(query, album, artist)) && nb < JM_SEARCH_ALB) {
            int k = JM_SEARCH_ART;
            while (k < JM_SEARCH_ART + nb && v[k].id != bid) k++;
            if (k == JM_SEARCH_ART + nb) {
                v[k].id = bid;
                snprintf(v[k].name, sizeof v[k].name, "%s", album);
                snprintf(v[k].sub, sizeof v[k].sub, "%s", artist);
                snprintf(v[k].img, sizeof v[k].img, "%s", img);
                nb++;
            }
        }
    }
    memmove(v + na, v + JM_SEARCH_ART, sizeof *v * (size_t)nb);          /* artistes puis albums, sans trou */
    r->it = v; r->nart = na; r->nit = na + nb;
}

/* ------------------------------------------------------------------ tri (choix gardes, un par genre de page) */
#define SORT_FILE DATA_DIR "/online_sort"
static int sortv[JQ_AU_SEARCH + 1] = {[JQ_POPULAR] = 0, [JQ_GENRE] = 1, [JQ_TOP] = 2};      /* valeurs d'origine : l'ordre d'avant les choix */
static int sort_loaded;
static const char *const SORT_JM_TRK[] = {N_("Cette semaine"), N_("Ce mois"), N_("Depuis toujours"), N_("Plus récents")};
static const char *const SORT_SEARCH[] = {N_("Pertinence"), N_("Populaires"), N_("Plus récents")};
static const char *const SORT_AU_TRK[] = {N_("Cette semaine"), N_("Ce mois"), N_("Depuis toujours")};
static int sort_tab(int kind, const char *const **t)
{
    switch (kind) {
    case JQ_POPULAR: case JQ_TOP: case JQ_GENRE: *t = SORT_JM_TRK; return 4;
    case JQ_SEARCH: case JQ_AU_SEARCH: *t = SORT_SEARCH; return 3;
    case JQ_AU_TREND: case JQ_AU_GENRE: *t = SORT_AU_TRK; return 3;
    }
    *t = NULL;
    return 0;
}
static void sort_load(void)                           /* mx tenu */
{
    if (sort_loaded) return;
    sort_loaded = 1;
    FILE *f = fopen(SORT_FILE, "r");
    char l[48];
    while (f && fgets(l, sizeof l, f)) {
        int k, v;
        const char *const *t;
        if (sscanf(l, "%d=%d", &k, &v) == 2 && k >= 0 && k <= JQ_AU_SEARCH && v >= 0 && v < sort_tab(k, &t)) sortv[k] = v;
    }
    if (f) fclose(f);
}
static void sort_save(void)                           /* mx tenu */
{
    FILE *f = fopen(SORT_FILE ".tmp", "w");
    if (!f) return;
    for (int k = 0; k <= JQ_AU_SEARCH; k++) {
        const char *const *t;
        if (sort_tab(k, &t)) fprintf(f, "%d=%d\n", k, sortv[k]);
    }
    int ok = !ferror(f);
    ok = fclose(f) == 0 && ok;
    if (ok) rename(SORT_FILE ".tmp", SORT_FILE); else unlink(SORT_FILE ".tmp");
}
int jm_sort_n(int kind) { const char *const *t; return sort_tab(kind, &t); }
const char *jm_sort_name(int kind, int i)
{
    const char *const *t;
    int n = sort_tab(kind, &t);
    return i >= 0 && i < n ? tr(t[i]) : "";
}
const char *jm_sort_short(int kind, int i)
{
    static const char *const S1[] = {N_("Semaine"), N_("Mois"), N_("Toujours"), N_("Récents")}, *const S2[] = {N_("Pertinence"), N_("Populaires"), N_("Récents")},
                             *const S3[] = {N_("Semaine"), N_("Mois"), N_("Toujours")};
    const char *const *t;
    int n = sort_tab(kind, &t);
    if (i < 0 || i >= n) return "";
    return t == SORT_JM_TRK ? S1[i] : t == SORT_SEARCH ? S2[i] : S3[i];
}
int jm_sort_get(int kind)
{
    if (kind < 0 || kind > JQ_AU_SEARCH) return 0;
    pthread_mutex_lock(&mx);
    sort_load();
    int v = sortv[kind];
    pthread_mutex_unlock(&mx);
    return v;
}

static void pct_encode(char *q, size_t n, int l, const char *tag)      /* ajoute tag a q (a partir de l), encode pour une adresse */
{
    for (const unsigned char *p = (const unsigned char *)tag; *p && l + 4 < (int)n; p++)
        if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-' || *p == '.') q[l++] = (char)*p;
        else l += snprintf(q + l, n - (size_t)l, "%%%02X", *p);
    q[l] = 0;
}
static void make_url_au(const job_t *j, char *u, size_t n)
{
    char q[320] = "";
    int l;
    static const char *const TIME[] = {"week", "month", "allTime"}, *const SORT[] = {"relevant", "popular", "recent"};
    sort_load();
    int sv = sortv[j->kind];
    switch (j->kind) {
    case JQ_AU_UNDER: snprintf(q, sizeof q, "tracks/trending/underground?"); break;
    case JQ_AU_GENRE: l = snprintf(q, sizeof q, "tracks/trending?time=%s&genre=", TIME[sv]); pct_encode(q, sizeof q, l, j->tag); l = (int)strlen(q); snprintf(q + l, sizeof q - (size_t)l, "&"); break;
    case JQ_AU_SEARCH: l = snprintf(q, sizeof q, "tracks/search?sort_method=%s&query=", SORT[sv]); pct_encode(q, sizeof q, l, j->tag); l = (int)strlen(q); snprintf(q + l, sizeof q - (size_t)l, "&"); break;
    default: snprintf(q, sizeof q, "tracks/trending?time=%s&", TIME[sortv[JQ_AU_TREND]]); break;
    }
    snprintf(u, n, AU_API "%slimit=%d&offset=%d&app_name=" AU_APP, q, AU_BATCH, j->offset);
}
static void make_url(const job_t *j, char *u, size_t n)
{
    static const char *const JM_ORDER[] = {"popularity_week", "popularity_month", "popularity_total", "releasedate_desc"};
    char q[320] = "";
    sort_load();
    if (jq_is_au(j->kind)) { make_url_au(j, u, n); return; }
    if (jq_is_nv(j->kind)) { make_url_nv(j->kind, j->tag, j->offset, u, n); return; }
    switch (j->kind) {
    case JQ_POPULAR: snprintf(q, sizeof q, "tracks/?order=%s&imagesize=300", JM_ORDER[sortv[JQ_POPULAR]]); break;
    case JQ_TOP: snprintf(q, sizeof q, "tracks/?order=%s&imagesize=300", JM_ORDER[sortv[JQ_TOP]]); break;
    case JQ_GENRE: snprintf(q, sizeof q, "tracks/?tags=%s&order=%s&imagesize=300", j->tag, JM_ORDER[sortv[JQ_GENRE]]); break;
    case JQ_NEW: {
        char from[16], to[16];
        time_t now = time(NULL), then = now - 60 * 86400;
        struct tm tm;
        gmtime_r(&then, &tm); strftime(from, sizeof from, "%Y-%m-%d", &tm);
        gmtime_r(&now, &tm); strftime(to, sizeof to, "%Y-%m-%d", &tm);
        snprintf(q, sizeof q, "albums/?datebetween=%s_%s&order=popularity_week&imagesize=300", from, to);
        break;
    }
    case JQ_ALBUMS: snprintf(q, sizeof q, "albums/?order=popularity_week&imagesize=300"); break;
    case JQ_ARTISTS: snprintf(q, sizeof q, "artists/?order=popularity_total&hasimage=true"); break;
    case JQ_PLAYLISTS: snprintf(q, sizeof q, "playlists/?namesearch=best+of"); break;
    case JQ_ALBUM: snprintf(q, sizeof q, "tracks/?album_id=%u&imagesize=300", j->id); break;
    case JQ_ARTIST: snprintf(q, sizeof q, "albums/?artist_id=%u&imagesize=300", j->id); break;
    case JQ_PLAYLIST: snprintf(q, sizeof q, "playlists/tracks/?id=%u&imagesize=300", j->id); break;
    case JQ_SEARCH: {                                  /* « boost » plutot que « order » : garde la pertinence (doc v3.0) */
        static const char *const BY[] = {"boost=popularity_total", "order=popularity_total", "order=releasedate_desc"};
        int l = snprintf(q, sizeof q, "tracks/?%s&imagesize=300&search=", BY[sortv[JQ_SEARCH]]);
        pct_encode(q, sizeof q, l, j->tag);
        break;
    }
    }
    int limit = j->kind == JQ_ALBUM ? 100 : j->kind == JQ_PLAYLIST ? 1 : j->kind == JQ_SEARCH ? JM_SEARCH_BATCH : JM_BATCH;
    snprintf(u, n, API "%s&client_id=%s&format=json&limit=%d&offset=%d", q, client_id, limit, j->offset);
}
/* 0 : reponse exploitee ; -1 : a retenter ; -2 : identifiant refuse */
static int parse_au(const job_t *j, const char *doc, result_t *r)
{
    const char *res = js_find(doc, "data");
    if (!res || !js_first(res)) { if (res && *res == '[') return 0; return -1; }          /* « [] » : rien, mais une reponse valable */
    tlist_t l = {malloc(sizeof(tstr_t) * JM_MAX), malloc(sizeof(otrack_t) * JM_MAX), 0};
    if (!l.s || !l.v) { free(l.s); free(l.v); return -1; }
    int got = 0;
    for (const char *o = js_first(res); o; o = js_next(o)) { add_track_au(&l, o); got++; }
    r->raw = got;
    r->lib = l.n ? lib_online(l.v, l.n) : NULL;
    r->n = r->lib ? l.n : 0;
    free(l.s); free(l.v);
    r->more = got >= AU_BATCH && j->offset + got < JM_MAX;
    return 0;
}
static int parse(const job_t *j, const char *doc, result_t *r)
{
    if (jq_is_au(j->kind)) return parse_au(j, doc, r);
    if (jq_is_nv(j->kind)) return parse_nv(j->kind, j->offset, doc, &r->it, &r->n, &r->nart, &r->nit, &r->raw, &r->more, &r->lib);
    const char *h = js_find(doc, "headers"), *res = js_find(doc, "results");
    long code = h ? js_int(h, "code", -1) : -1;
    if (code == 5 || code == 11) return -2;
    if (code != 0 || !res) return -1;
    int got = 0;
    if (jq_is_tracks(j->kind)) {
        tlist_t l = {malloc(sizeof(tstr_t) * JM_MAX), malloc(sizeof(otrack_t) * JM_MAX), 0};
        if (!l.s || !l.v) { free(l.s); free(l.v); return -1; }
        if (j->kind == JQ_PLAYLIST) {                /* une liste porte ses titres dans « tracks » */
            const char *p = js_first(res), *tr = p ? js_find(p, "tracks") : NULL;
            if (tr) playlist_tracks(&l, tr, client_id, &cancel);
        } else
            for (const char *o = js_first(res); o; o = js_next(o)) add_track(&l, o, NULL, NULL);
        if (j->kind == JQ_SEARCH && !j->offset) derive(r, res, j->tag);
        if (j->kind == JQ_ALBUM) qsort(l.v, (size_t)l.n, sizeof *l.v, by_position);
        got = l.n;
        r->raw = got;
        r->lib = l.n ? lib_online(l.v, l.n) : NULL;
        r->n = r->lib ? l.n : 0;
        free(l.s); free(l.v);
        r->more = (j->kind == JQ_POPULAR || j->kind == JQ_TOP || j->kind == JQ_GENRE || j->kind == JQ_SEARCH) && got == (j->kind == JQ_SEARCH ? JM_SEARCH_BATCH : JM_BATCH) && j->offset + got < JM_MAX;
    } else {
        int kind = j->kind == JQ_ARTISTS || j->kind == JQ_PLAYLISTS ? j->kind : JQ_ALBUMS;
        r->it = malloc(sizeof(jitem_t) * JM_MAX);
        if (!r->it) return -1;
        for (const char *o = js_first(res); o; o = js_next(o)) { add_item(r->it, &r->n, kind, o); got++; }
        r->raw = got;
        jitem_t *s = r->n ? realloc(r->it, sizeof(jitem_t) * (size_t)r->n) : NULL;
        if (s) r->it = s;
        r->more = j->kind != JQ_ARTIST && got == JM_BATCH && j->offset + got < JM_MAX;
    }
    return 0;
}
static void result_free(result_t *r)
{
    if (r->lib) lib_unref(r->lib);
    free(r->it);
    memset(r, 0, sizeof *r);
}
static void *worker(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&mx);
    for (;;) {
        while (!job_pending) pthread_cond_wait(&cv, &mx);
        job_t j = job;
        unsigned g = gen;
        job_pending = 0;
        job_active = 1;
        cancel.stop = 0;
        char url[600];
        make_url(&j, url, sizeof url);
        result_t r;
        memset(&r, 0, sizeof r);
        r.j = j;
        r.state = JS_ERR;
        for (int t = 0; t < TRIES && g == gen; t++) {
            pthread_mutex_unlock(&mx);
            size_t len = 0;
            char *doc = (char *)web_get(url, jq_is_nv(j.kind) ? NV_DOC_MAX : DOC_MAX, &len, &cancel);
            int rc = doc ? parse(&j, doc, &r) : -1;
            if (rc && g == gen) L("%s : essai %d manque (%s)", jq_is_nv(j.kind) ? "navidrome" : "jamendo", t + 1, doc ? "le service repond une erreur" : "pas de reponse");
            free(doc);
            pthread_mutex_lock(&mx);
            if (rc == 0) { r.state = JS_OK; break; }
            if (rc == -2) { r.state = JS_NOKEY; break; }
            if (wifi_down()) { r.state = JS_OFFLINE; break; }
            if (t + 1 < TRIES) {                      /* attente interrompue par une nouvelle demande */
                struct timespec ts;
                clock_gettime(CLOCK_REALTIME, &ts);
                ts.tv_sec += t + 1;
                while (g == gen && pthread_cond_timedwait(&cv, &mx, &ts) == 0) {}
            }
        }
        job_active = 0;
        if (g != gen) { result_free(&r); continue; }
        if (done_ready) result_free(&done);
        done = r;
        done_ready = 1;
        L("%s : liste %d : %s, %d element(s)", jq_is_nv(j.kind) ? "navidrome" : "jamendo", j.kind, r.state == JS_OK ? "recue" : r.state == JS_NOKEY ? "identifiant refuse" : "sans reponse", r.n);
    }
    return NULL;
}

/* ------------------------------------------------------------------ pages (fil de l'interface) */
static jpage_t pages[NPAGES];
static unsigned clock_used;

static int same(const jpage_t *p, int kind, uint32_t id, const char *tag)
{
    return p->state && p->kind == kind && p->id == id && !strcmp(p->tag, tag);
}
static void page_clear(jpage_t *p)
{
    if (p->lib) lib_unref(p->lib);
    free(p->idx);
    free(p->it);
    memset(p, 0, sizeof *p);
}
static void request(const jpage_t *p, int offset)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    job.kind = p->kind; job.id = p->id; job.offset = offset;
    memcpy(job.tag, p->tag, sizeof job.tag);
    spawn(worker, &worker_started);
    job_pending = worker_started;
    pthread_cond_signal(&cv);
    pthread_mutex_unlock(&mx);
}
static int in_progress(const jpage_t *p)
{
    pthread_mutex_lock(&mx);
    int r = (job_pending || job_active) && job.kind == p->kind && job.id == p->id && !strcmp(job.tag, p->tag);
    if (done_ready && done.j.kind == p->kind && done.j.id == p->id && !strcmp(done.j.tag, p->tag)) r = 1;
    pthread_mutex_unlock(&mx);
    return r;
}
static void start(jpage_t *p)
{
    if (jq_is_nv(p->kind) ? !nv_configured() : !jq_is_au(p->kind) && !jm_has_key()) { p->state = JS_NOKEY; return; }
    if (wifi_down()) { p->state = JS_OFFLINE; return; }
    p->state = JS_LOADING;
    request(p, 0);
}
jpage_t *jm_page(int kind, uint32_t id, const char *tag)
{
    if (!tag) tag = "";
    jpage_t *p = NULL, *old = &pages[0];
    for (int i = 0; i < NPAGES; i++) {
        if (same(&pages[i], kind, id, tag)) { p = &pages[i]; break; }
        if (pages[i].used < old->used) old = &pages[i];
    }
    if (!p) {
        p = old;
        page_clear(p);
        p->kind = kind; p->id = id;
        snprintf(p->tag, sizeof p->tag, "%s", tag);
        start(p);
    } else if (p->state == JS_LOADING && !in_progress(p)) start(p);          /* demande abandonnee en route */
    p->used = ++clock_used;
    return p;
}
jpage_t *jm_peek(int kind, uint32_t id, const char *tag)
{
    if (!tag) tag = "";
    for (int i = 0; i < NPAGES; i++)
        if (same(&pages[i], kind, id, tag)) { pages[i].used = ++clock_used; return &pages[i]; }
    return NULL;
}
void jm_retry(int kind, uint32_t id, const char *tag)
{
    jpage_t *p = jm_page(kind, id, tag);
    if (p->state != JS_LOADING) start(p);
}
void jm_more(int kind, uint32_t id, const char *tag)
{
    jpage_t *p = jm_page(kind, id, tag);
    if (p->state != JS_OK || !p->more) return;
    p->more = 2;                                      /* demande partie */
    request(p, p->raw);
}
void jm_cancel(void)
{
    pthread_mutex_lock(&mx);
    gen++;
    web_abort(&cancel);
    job_pending = 0;
    pthread_mutex_unlock(&mx);
    for (int i = 0; i < NPAGES; i++) if (pages[i].more == 2) pages[i].more = 1;
}
void jm_forget(int kind)
{
    jm_cancel();
    pthread_mutex_lock(&mx);
    if (done_ready && (kind < 0 || done.j.kind == kind)) { result_free(&done); done_ready = 0; }
    pthread_mutex_unlock(&mx);
    for (int i = 0; i < NPAGES; i++) if (pages[i].state && (kind < 0 || pages[i].kind == kind)) page_clear(&pages[i]);
}
void jm_sort_set(int kind, int v)
{
    const char *const *t;
    if (kind < 0 || kind > JQ_AU_SEARCH || v < 0 || v >= sort_tab(kind, &t)) return;
    pthread_mutex_lock(&mx);
    sort_load();
    int changed = sortv[kind] != v;
    sortv[kind] = v;
    if (changed) sort_save();
    pthread_mutex_unlock(&mx);
    if (!changed) return;
    jm_cancel();                                      /* la demande en cours (ancien tri) ne vaut plus */
    pthread_mutex_lock(&mx);
    if (done_ready && done.j.kind == kind) { result_free(&done); done_ready = 0; }
    pthread_mutex_unlock(&mx);
    for (int i = 0; i < NPAGES; i++) if (pages[i].state && pages[i].kind == kind) page_clear(&pages[i]);
}
static int *seq(int n)
{
    int *a = malloc(sizeof(int) * (size_t)(n ? n : 1));
    for (int i = 0; a && i < n; i++) a[i] = i;
    return a;
}
int jm_poll(void)
{
    pthread_mutex_lock(&mx);
    if (!done_ready) { pthread_mutex_unlock(&mx); return 0; }
    result_t r = done;
    memset(&done, 0, sizeof done);
    done_ready = 0;
    pthread_mutex_unlock(&mx);
    jpage_t *p = NULL;
    for (int i = 0; i < NPAGES; i++)
        if (same(&pages[i], r.j.kind, r.j.id, r.j.tag)) p = &pages[i];
    if (!p) { result_free(&r); return 0; }
    if (r.j.offset == 0) {
        if (p->lib) lib_unref(p->lib);
        free(p->idx); free(p->it);
        p->lib = r.lib; p->it = r.it; p->idx = NULL;
        p->n = r.n; p->more = r.more; p->state = r.state;
        p->nart = r.nart; p->nit = r.nit; p->raw = r.raw;
        r.lib = NULL; r.it = NULL;
        if (p->lib) p->idx = seq(p->n);
        if (jq_is_tracks(p->kind) && !p->idx) p->n = 0;
    } else if (r.state != JS_OK || r.j.offset != p->raw) {
        p->more = 1;                                  /* « Voir plus » reste propose */
    } else if (r.n && jq_is_tracks(p->kind) && p->lib) {
        int *b = seq(r.n);
        lib_t *all = b ? lib_compose(p->lib, p->idx, p->n, r.lib, b, r.n) : NULL;
        int *a = all ? seq(p->n + r.n) : NULL;
        if (a) {
            lib_unref(p->lib); free(p->idx);
            p->lib = all; p->idx = a; p->n += r.n; p->raw += r.raw; p->more = r.more;
        } else {
            if (all) lib_unref(all);
            p->more = 0;
        }
        free(b);
    } else if (r.n && p->it) {
        jitem_t *all = realloc(p->it, sizeof(jitem_t) * (size_t)(p->n + r.n));
        if (all) {
            memcpy(all + p->n, r.it, sizeof(jitem_t) * (size_t)r.n);
            p->it = all; p->n += r.n; p->raw += r.raw; p->more = r.more;
        } else p->more = 0;
    } else p->more = 0;
    result_free(&r);
    return 1;
}

/* ------------------------------------------------------------------ images : vignettes des listes et pochette */
#define IQ 12
#define TH_FILES_MAX 150
static pthread_cond_t icv = PTHREAD_COND_INITIALIZER;
static char iq[IQ][160], art_want[160], art_have[160], art_busy[160], art_fail[160];
static time_t art_failed_at;
#define IMG_RETRY_S 30                                 /* image manquee : pas de nouvel essai avant */
static time_t mono_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec;
}
static int niq, img_started, nfiles;
static unsigned irev;
static webcancel_t icancel = {0, -1};

static int lan_host(const char *u)                    /* http://<adresse privee>[:port]/... : serveur DLNA du reseau local */
{
    unsigned a, b, c, d;
    if (strncmp(u, "http://", 7) || sscanf(u + 7, "%u.%u.%u.%u", &a, &b, &c, &d) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return 0;
    return a == 10 || (a == 192 && b == 168) || (a == 172 && b >= 16 && b <= 31);
}
static int allowed_image(const char *u)               /* seules les images servies par Jamendo, Audius, Navidrome ou un serveur DLNA local */
{
    if (!strncmp(u, "nv:", 3)) return nv_id_ok(u + 3);
    if (lan_host(u)) return 1;
    if (strncmp(u, "https://", 8)) return 0;
    const char *h = u + 8;
    size_t n = strcspn(h, "/?#:");
    if (n >= 12 && !strncmp(h + n - 12, ".jamendo.com", 12)) return 1;
    size_t l = strlen(u);                                  /* Audius : pochettes servies par des serveurs de contenu variables */
    return l > 12 && !strncmp(u + l - 12, "/150x150.jpg", 12) ? 1 : l > 12 && !strncmp(u + l - 12, "/480x480.jpg", 12);
}
static void th_name(const char *url, char *out, size_t n)
{
    uint32_t h = 2166136261u;
    for (const char *p = url; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
    snprintf(out, n, IMG_DIR "/%08x.th", h);
}
static uint16_t *fetch_image(const char *url, int px)
{
    size_t len = 0;
    char nv[600];
    if (!strncmp(url, "nv:", 3)) {                        /* Navidrome : l'adresse (et le jeton) se fabriquent a la demande */
        if (nv_cover_url(url + 3, px <= TH_PX ? 64 : 300, nv, sizeof nv)) return NULL;
        url = nv;
    }
    uint8_t *img = web_get(url, 600 * 1024, &len, &icancel);
    if (!img) return NULL;
    uint16_t *r = cover_decode(img, len, px);
    free(img);
    return r;
}
static void save(const char *name, const uint16_t *px, size_t bytes)
{
    char tmp[80];
    snprintf(tmp, sizeof tmp, IMG_DIR "/part");
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = !bytes || fwrite(px, 1, bytes, f) == bytes;
    ok = fclose(f) == 0 && ok;
    if (ok) rename(tmp, name); else unlink(tmp);
}
static void prune(void)
{
    DIR *d = opendir(IMG_DIR);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l < 4 || strcmp(e->d_name + l - 3, ".th")) continue;
        char p[300];
        snprintf(p, sizeof p, IMG_DIR "/%s", e->d_name);
        unlink(p);
    }
    closedir(d);
}
void jm_img_clear(void) { prune(); }                    /* vignettes en memoire vive : a la demande ensuite */
static void *img_worker(void *arg)
{
    (void)arg;
    mkdir(IMG_DIR, 0700);
    prune();
    pthread_mutex_lock(&mx);
    for (;;) {
        while (!niq && !art_want[0]) pthread_cond_wait(&icv, &mx);
        char url[160], name[80];
        int art = art_want[0] != 0;
        if (art) {
            memcpy(url, art_want, sizeof url);
            memcpy(art_busy, art_want, sizeof url);
            art_want[0] = 0;
        } else
            memcpy(url, iq[--niq], sizeof url);          /* la derniere ligne demandee d'abord : c'est celle a l'ecran */
        pthread_mutex_unlock(&mx);
        if (art) {
            char big[200];                                   /* Audius : la pochette de l'ecran de lecture est la version 480 px */
            size_t ul = strlen(url);
            if (ul > 12 && !strcmp(url + ul - 12, "/150x150.jpg")) snprintf(big, sizeof big, "%.*s/480x480.jpg", (int)(ul - 12), url);
            else snprintf(big, sizeof big, "%s", url);
            uint16_t *px = fetch_image(big, COVER_PX);
            if (px) save(ART_FILE, px, (size_t)COVER_PX * COVER_PX * 2);
            pthread_mutex_lock(&mx);
            if (px) memcpy(art_have, url, sizeof art_have);
            else { memcpy(art_fail, url, sizeof art_fail); art_failed_at = mono_s(); }
            art_busy[0] = 0;
            free(px);
        } else {
            char small[160];
            const char *w = strstr(url, "width=300");
            if (w) snprintf(small, sizeof small, "%.*swidth=60%s", (int)(w - url), url, w + 9);
            else snprintf(small, sizeof small, "%s", url);
            th_name(url, name, sizeof name);
            if (nfiles >= TH_FILES_MAX) { prune(); nfiles = 0; }
            uint16_t *px = fetch_image(small, TH_PX);
            save(name, px, px ? (size_t)TH_PX * TH_PX * 2 : 0);          /* fichier vide : image absente */
            nfiles++;
            free(px);
            pthread_mutex_lock(&mx);
        }
        irev++;
    }
    return NULL;
}
int jm_thumb(const char *url, uint16_t *dst)
{
    if (!allowed_image(url) || strlen(url) >= sizeof iq[0]) return -1;
    char name[80];
    th_name(url, name, sizeof name);
    FILE *f = fopen(name, "rb");
    if (f) {
        size_t n = (size_t)TH_PX * TH_PX;
        int ok = fread(dst, 2, n, f) == n;
        struct stat st;
        int old = !ok && !fstat(fileno(f), &st) && time(NULL) - st.st_mtime >= IMG_RETRY_S;
        fclose(f);
        if (!old) return ok ? 1 : -1;
        unlink(name);                                  /* le reseau a pu revenir : on redemande */
    }
    pthread_mutex_lock(&mx);
    spawn(img_worker, &img_started);
    int k = 0;
    while (k < niq && strcmp(iq[k], url)) k++;
    if (k < niq) memmove(iq[k], iq[k + 1], (size_t)(niq - 1 - k) * sizeof iq[0]), niq--;
    if (niq == IQ) memmove(iq[0], iq[1], (IQ - 1) * sizeof iq[0]), niq--;
    snprintf(iq[niq++], sizeof iq[0], "%s", url);
    pthread_cond_signal(&icv);
    pthread_mutex_unlock(&mx);
    return 0;
}
void jm_art_request(const char *url)
{
    if (!allowed_image(url) || strlen(url) >= sizeof art_want) return;
    pthread_mutex_lock(&mx);
    int wait = !strcmp(url, art_fail) && mono_s() - art_failed_at < IMG_RETRY_S;
    if (!wait && strcmp(url, art_have) && strcmp(url, art_busy)) {
        spawn(img_worker, &img_started);
        snprintf(art_want, sizeof art_want, "%s", url);
        pthread_cond_signal(&icv);
    }
    pthread_mutex_unlock(&mx);
}
int jm_art_ready(const char *url)
{
    pthread_mutex_lock(&mx);
    int r = url[0] && !strcmp(url, art_have);
    pthread_mutex_unlock(&mx);
    return r;
}
const char *jm_art_file(void) { return ART_FILE; }
unsigned jm_img_rev(void)
{
    pthread_mutex_lock(&mx);
    unsigned r = irev;
    pthread_mutex_unlock(&mx);
    return r;
}
