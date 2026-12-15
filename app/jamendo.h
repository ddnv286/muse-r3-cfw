/* jamendo.h: client of the Jamendo API (v3.0): lists for the Library, addresses of the files, pictures.
 * The network lives in two threads (lists, pictures); the pages belong only to the interface thread (jm_page, jm_poll).
 * The application identifier is read from DATA_DIR/online.conf (jamendo_client_id=...); it is never logged. */
#ifndef JAMENDO_H
#define JAMENDO_H
#include "app.h"

enum { JQ_POPULAR, JQ_NEW, JQ_GENRE, JQ_PLAYLISTS, JQ_ARTISTS, JQ_ALBUMS, JQ_TOP, JQ_ALBUM, JQ_ARTIST, JQ_PLAYLIST, JQ_SEARCH,
       JQ_AU_TREND, JQ_AU_UNDER, JQ_AU_GENRE, JQ_AU_SEARCH,        /* Audius (tracks only, without a key) */
       /* Navidrome (subsonic.c): the open item is designated by a text (tag), not by a number */
       JQ_NV_ARTISTS, JQ_NV_ARTIST, JQ_NV_ALBUMS, JQ_NV_NEW, JQ_NV_PLAYED, JQ_NV_RANDOM, JQ_NV_ALBUM, JQ_NV_PLAYLISTS,
       JQ_NV_PLAYLIST, JQ_NV_STARRED, JQ_NV_SEARCH,
       JQ_NV_GENRES, JQ_NV_GENRE };                     /* genres of the server (name in name), then albums of a genre (name in tag) */
enum { JS_LOADING = 1, JS_OK, JS_OFFLINE, JS_ERR, JS_NOKEY };
#define JM_BATCH 50                          /* items requested at once */
#define JM_MAX   200                         /* at most per page ("See more") */
#define JM_SEARCH_BATCH 40                  /* tracks of a Jamendo search page */
#define JM_SEARCH_MAX 64                     /* length of a free search (bytes) */
#define JM_SEARCH_ART 4                      /* artists and albums deduced from a search */
#define JM_SEARCH_ALB 8
#define NV_ITEMS_MAX 2000                    /* artists or albums of a personal server */
#define NV_TRACKS_MAX 500                    /* tracks of a playlist or of the favourites */
#define NV_ALB_BATCH 100
#define NV_SEARCH_BATCH 40

typedef struct { uint32_t id; char name[96], sub[72], img[128], sid[44]; } jitem_t;      /* album, artist or list; sid: Navidrome */
typedef struct {
    int kind;
    uint32_t id;                             /* open album, artist or list */
    char tag[JM_SEARCH_MAX + 1];             /* genre, or text of a search (JQ_SEARCH) */
    int state, n, more;
    int raw;                                 /* items received from the service (before unusable tracks are sorted out): offset of "See more" */
    int nart, nit;                           /* search: it[0..nart) artists then albums, up to nit */
    lib_t *lib; int *idx;                    /* page of tracks: partial library, indexes 0..n-1 */
    jitem_t *it;                             /* page of records */
    unsigned used;
} jpage_t;

static inline int jq_is_au(int kind) { return kind >= JQ_AU_TREND && kind <= JQ_AU_SEARCH; }
static inline int jq_is_nv(int kind) { return kind >= JQ_NV_ARTISTS; }
static inline int jq_is_album(int kind) { return kind == JQ_ALBUM || kind == JQ_NV_ALBUM; }
static inline int jq_is_artists(int kind) { return kind == JQ_ARTISTS || kind == JQ_NV_ARTISTS; }
static inline int jq_is_playlists(int kind) { return kind == JQ_PLAYLISTS || kind == JQ_NV_PLAYLISTS; }
static inline int jq_is_tracks(int kind) { return kind == JQ_POPULAR || kind == JQ_GENRE || kind == JQ_TOP || kind == JQ_ALBUM || kind == JQ_PLAYLIST || kind == JQ_SEARCH || jq_is_au(kind)
                                                  || kind == JQ_NV_ALBUM || kind == JQ_NV_PLAYLIST || kind == JQ_NV_STARRED || kind == JQ_NV_SEARCH; }
static inline int jq_child(int kind)                      /* page opened by touching a line of a page of records */
{
    if (jq_is_nv(kind)) return kind == JQ_NV_GENRES ? JQ_NV_GENRE : kind == JQ_NV_ARTISTS ? JQ_NV_ARTIST : kind == JQ_NV_PLAYLISTS ? JQ_NV_PLAYLIST : JQ_NV_ALBUM;
    return kind == JQ_ARTISTS ? JQ_ARTIST : kind == JQ_PLAYLISTS ? JQ_PLAYLIST : JQ_ALBUM;
}

jpage_t *jm_page(int kind, uint32_t id, const char *tag);   /* page in memory, or request started; never NULL */
jpage_t *jm_peek(int kind, uint32_t id, const char *tag);   /* page in memory or NULL, without requesting anything */
void     jm_retry(int kind, uint32_t id, const char *tag);
void     jm_more(int kind, uint32_t id, const char *tag);
/* Free search: jm_page(JQ_SEARCH, 0, text). A single request ("search" of the service, tracks, artists and albums by
 * relevance and popularity); the artists and albums are deduced from the received tracks (the requests by artist or
 * album name answer in 1 to 14 s, the one for tracks in 0.3 s). */
int      jm_poll(void);                                      /* 1: a page changed */
void     jm_cancel(void);                                    /* gives up the request in progress */

/* Sorting of a page: jm_sort_n returns 0 when the page has none. The choice holds for all the pages of the same kind (for
 * example all the Jamendo genres), it is kept in DATA_DIR/online_sort; changing it empties the pages of that kind. */
int      jm_sort_n(int kind);
const char *jm_sort_name(int kind, int i);
const char *jm_sort_short(int kind, int i);              /* short name (pill of the header) */
int      jm_sort_get(int kind);
void     jm_sort_set(int kind, int i);

int      jm_has_key(void);
void     jm_key_reload(void);                                /* the identifier changed */
void     jm_forget(int kind);                                /* forgets the pages of this kind (kind < 0: all) */
/* address of the file of a track (redirect of the service); 0 if ok. Never log it: it carries the identifier. */
int      jm_file_url(const char *track_id, int mp3, int download, char *out, size_t n);

/* Audius: address of the MP3 stream of a track ("au:<id>" without the prefix); 0 if ok. Redirected by the service to a content server. */
int      au_stream_url(const char *track_id, char *out, size_t n);

int      jm_thumb(const char *img_url, uint16_t *dst);       /* TH_PX: 1 filled, 0 on the way, -1 no picture */
void     jm_art_request(const char *img_url);                 /* cover of the player screen */
int      jm_art_ready(const char *img_url);
const char *jm_art_file(void);                               /* COVER_PX x COVER_PX RGB565 */
void     jm_img_clear(void);                                  /* deletes the thumbnails */
unsigned jm_img_rev(void);                                    /* increases when a picture arrives */
#endif
