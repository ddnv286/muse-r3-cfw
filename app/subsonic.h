/* subsonic.h: Navidrome server (Subsonic API): account, request addresses, listenings and favourites.
 * The addresses carry the access token: they are neither logged nor kept; the queue keeps "nv:<kind>:<id>"
 * (kind: f FLAC, m MP3, o other format read as it is, t to be transcoded by the server) and the covers
 * "nv:<picture id>". The account is in DATA_DIR/online.conf, with the other online settings. */
#ifndef SUBSONIC_H
#define SUBSONIC_H
#include <stddef.h>
#include <stdint.h>

#define NV_ROOT "/mnt/sd_0/Navidrome"        /* downloads: Artist/Album/NN - Title.ext */
#define NV_URL_MAX  100                      /* "http://host:port" */
#define NV_USER_MAX 48
#define NV_PASS_MAX 64

/* DATA_DIR/online.conf, "key=value" lines; the other lines are kept as they are */
int  onl_get(const char *key, char *out, size_t n);       /* 1: present and not empty */
int  onl_set(const char *key, const char *val);           /* val empty: removes the line; 0 ok */
int  onl_flag(const char *key, int def);

int  nv_configured(void);                                 /* address, user name and password present */
void nv_reload(void);                                     /* after an account change */
int  nv_clean_url(const char *in, char *out, size_t n);   /* typed text -> "http://host:port[/path]"; 0 ok */
int  nv_url(char *out, size_t n, const char *method, const char *params);   /* 0 ok; params already encoded */
int  nv_base(char *out, size_t n);                        /* address of the server, without a signature (so without computing); 0 ok */
void nv_encode(char *out, size_t n, const char *s);       /* for a value of params */
int  nv_id_ok(const char *id);                            /* letters, digits, - and _: safe in an address */
int  nv_stream_url(const char *id, int mp3, char *out, size_t n);   /* mp3: transcoded to 320 kbit/s by the server */
int  nv_download_url(const char *id, char *out, size_t n);
int  nv_cover_url(const char *cover_id, int px, char *out, size_t n);

/* connection test, in a separate thread */
void nv_test_start(void);
int  nv_test_state(char *msg, size_t n);                  /* 0: never, 1: in progress, 2: finished (msg filled) */

/* Listenings ("scrobble"): to be called regularly with the playback state. A track counts once half of it has been heard,
 * or 4 minutes. Favourites ("star"): the request leaves in the background. Nothing here blocks the caller. */
void nv_play_tick(const char *path, int playing, uint32_t pos_ms, uint32_t dur_ms);
void nv_star(const char *id, int on);
int  nv_starred(const char *id, int dflt);                /* choice made here since startup, otherwise dflt */
int  nv_star_failed(void);                                /* 1 once if the server refused or stays unreachable */
#endif
