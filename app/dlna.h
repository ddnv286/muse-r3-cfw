/* dlna.h: DLNA / UPnP music servers of the local network (NAS, router, PC: MiniDLNA, Synology, Plex, Serviio...).
 * Discovery by SSDP (UDP multicast), browsing through the ContentDirectory service (SOAP "Browse"), direct reading of the
 * files over HTTP (FLAC and MP3 streamed, see netfile.h; WAV, AAC/M4A, ALAC, OGG, Opus, WMA and AIFF by FFmpeg
 * on a temporary copy, see netcache.h). A single worker thread; the pages belong only to the interface
 * thread (dn_page, dn_poll), like those of Jamendo. Playback writes nothing to the card or to the flash
 * memory; downloading a track is done by jmdl.c. */
#ifndef DLNA_H
#define DLNA_H
#include "app.h"

enum { DS_LOADING = 1, DS_OK, DS_OFFLINE, DS_ERR, DS_DENIED };       /* DS_DENIED: the server refuses this client (403) */
#define DL_OID 96                            /* identifier of a server object (bytes, with the final zero) */
#define DL_MAXSRV 8
#define DL_BATCH 100                         /* items requested at once */
#define DL_MAX 400                           /* at most per folder ("See more") */

typedef struct {
    char name[96], sub[64], img[128], oid[DL_OID];
    int ti;                                  /* >= 0: track (index in lib); -1: folder */
} dlrow_t;
typedef struct {
    int srv;
    char oid[DL_OID];
    int state, n, more, raw, nskip;          /* n lines; raw: items received from the server (offset of "See more"); nskip: tracks in a format that is not read */
    dlrow_t *row;
    lib_t *lib; int *idx; int nt;            /* the tracks of the page: partial library, indexes 0..nt-1 */
    unsigned used;
} dpage_t;

/* servers */
void dn_scan(void);                          /* searches for servers (asynchronous, 3 to 5 s) */
int  dn_scanning(void);
int  dn_nsrv(void);
const char *dn_srv_name(int i);
const char *dn_srv_sub(int i);

/* pages: folder oid of server srv ("0": the root) */
dpage_t *dn_page(int srv, const char *oid);  /* page in memory, or request started; never NULL */
dpage_t *dn_peek(int srv, const char *oid);
void     dn_retry(int srv, const char *oid);
void     dn_more(int srv, const char *oid);
int      dn_poll(void);                      /* 1: a page or the list of servers changed */
void     dn_cancel(void);

/* path of a track: "dl:f:<address>" (FLAC), "dl:m:<address>" (MP3) or "dl:o:<address>" (other format, read by FFmpeg) */
int      dn_track_url(const char *path, char *url, size_t n, int *kind);       /* 0 if the path is of this kind; kind: 'f', 'm' or 'o' */
void     dn_format_name(const char *path, char *o, size_t n);
#endif
