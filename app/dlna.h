/* dlna.h : serveurs de musique DLNA / UPnP du reseau local (NAS, box, PC : MiniDLNA, Synology, Plex, Serviio...).
 * Decouverte par SSDP (multicast UDP), parcours par le service ContentDirectory (SOAP « Browse »), lecture directe des
 * fichiers par HTTP (FLAC et MP3 au fil de l'eau, voir netfile.h ; WAV, AAC/M4A, ALAC, OGG, Opus, WMA et AIFF par FFmpeg
 * sur une copie temporaire, voir netcache.h). Un seul fil de travail ; les pages n'appartiennent qu'au fil
 * de l'interface (dn_page, dn_poll), comme celles de Jamendo. La lecture n'ecrit rien sur la carte ni en memoire
 * flash ; le telechargement d'un titre est fait par jmdl.c. */
#ifndef DLNA_H
#define DLNA_H
#include "app.h"

enum { DS_LOADING = 1, DS_OK, DS_OFFLINE, DS_ERR, DS_DENIED };       /* DS_DENIED : le serveur refuse ce client (403) */
#define DL_OID 96                            /* identifiant d'un objet du serveur (octets, avec le zero final) */
#define DL_MAXSRV 8
#define DL_BATCH 100                         /* elements demandes d'un coup */
#define DL_MAX 400                           /* au plus par dossier (« Voir plus ») */

typedef struct {
    char name[96], sub[64], img[128], oid[DL_OID];
    int ti;                                  /* >= 0 : titre (indice dans lib) ; -1 : dossier */
} dlrow_t;
typedef struct {
    int srv;
    char oid[DL_OID];
    int state, n, more, raw, nskip;          /* n lignes ; raw : elements recus du serveur (decalage de « Voir plus ») ; nskip : titres d'un format non lu */
    dlrow_t *row;
    lib_t *lib; int *idx; int nt;            /* les titres de la page : bibliotheque partielle, indices 0..nt-1 */
    unsigned used;
} dpage_t;

/* serveurs */
void dn_scan(void);                          /* cherche les serveurs (asynchrone, 3 a 5 s) */
int  dn_scanning(void);
int  dn_nsrv(void);
const char *dn_srv_name(int i);
const char *dn_srv_sub(int i);

/* pages : dossier oid du serveur srv ("0" : la racine) */
dpage_t *dn_page(int srv, const char *oid);  /* page en memoire, ou demande lancee ; jamais NULL */
dpage_t *dn_peek(int srv, const char *oid);
void     dn_retry(int srv, const char *oid);
void     dn_more(int srv, const char *oid);
int      dn_poll(void);                      /* 1 : une page ou la liste des serveurs a change */
void     dn_cancel(void);

/* chemin d'un titre : « dl:f:<adresse> » (FLAC), « dl:m:<adresse> » (MP3) ou « dl:o:<adresse> » (autre format, lu par FFmpeg) */
int      dn_track_url(const char *path, char *url, size_t n, int *kind);       /* 0 si le chemin est de ce genre ; kind : 'f', 'm' ou 'o' */
void     dn_format_name(const char *path, char *o, size_t n);
#endif
