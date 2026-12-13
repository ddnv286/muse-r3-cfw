/* jamendo.h : client de l'API Jamendo (v3.0) : listes pour la Bibliotheque, adresses des fichiers, images.
 * Le reseau vit dans deux fils (listes, images) ; les pages n'appartiennent qu'au fil de l'interface (jm_page, jm_poll).
 * L'identifiant d'application est lu dans DATA_DIR/online.conf (jamendo_client_id=...) ; il n'est jamais journalise. */
#ifndef JAMENDO_H
#define JAMENDO_H
#include "app.h"

enum { JQ_POPULAR, JQ_NEW, JQ_GENRE, JQ_PLAYLISTS, JQ_ARTISTS, JQ_ALBUMS, JQ_TOP, JQ_ALBUM, JQ_ARTIST, JQ_PLAYLIST, JQ_SEARCH,
       JQ_AU_TREND, JQ_AU_UNDER, JQ_AU_GENRE, JQ_AU_SEARCH,        /* Audius (titres seulement, sans cle) */
       /* Navidrome (subsonic.c) : l'element ouvert est designe par un texte (tag), pas par un numero */
       JQ_NV_ARTISTS, JQ_NV_ARTIST, JQ_NV_ALBUMS, JQ_NV_NEW, JQ_NV_PLAYED, JQ_NV_RANDOM, JQ_NV_ALBUM, JQ_NV_PLAYLISTS,
       JQ_NV_PLAYLIST, JQ_NV_STARRED, JQ_NV_SEARCH,
       JQ_NV_GENRES, JQ_NV_GENRE };                     /* genres du serveur (nom dans name), puis albums d'un genre (nom dans tag) */
enum { JS_LOADING = 1, JS_OK, JS_OFFLINE, JS_ERR, JS_NOKEY };
#define JM_BATCH 50                          /* elements demandes d'un coup */
#define JM_MAX   200                         /* au plus par page (« Voir plus ») */
#define JM_SEARCH_BATCH 40                  /* titres d'une page de recherche Jamendo */
#define JM_SEARCH_MAX 64                     /* longueur d'une recherche libre (octets) */
#define JM_SEARCH_ART 4                      /* artistes et albums deduits d'une recherche */
#define JM_SEARCH_ALB 8
#define NV_ITEMS_MAX 2000                    /* artistes ou albums d'un serveur personnel */
#define NV_TRACKS_MAX 500                    /* titres d'une playlist ou des favoris */
#define NV_ALB_BATCH 100
#define NV_SEARCH_BATCH 40

typedef struct { uint32_t id; char name[96], sub[72], img[128], sid[44]; } jitem_t;      /* album, artiste ou liste ; sid : Navidrome */
typedef struct {
    int kind;
    uint32_t id;                             /* album, artiste ou liste ouverte */
    char tag[JM_SEARCH_MAX + 1];             /* genre, ou texte d'une recherche (JQ_SEARCH) */
    int state, n, more;
    int raw;                                 /* elements recus du service (avant tri des titres inutilisables) : decalage de « Voir plus » */
    int nart, nit;                           /* recherche : it[0..nart) artistes puis albums, jusqu'a nit */
    lib_t *lib; int *idx;                    /* page de titres : bibliotheque partielle, indices 0..n-1 */
    jitem_t *it;                             /* page de fiches */
    unsigned used;
} jpage_t;

static inline int jq_is_au(int kind) { return kind >= JQ_AU_TREND && kind <= JQ_AU_SEARCH; }
static inline int jq_is_nv(int kind) { return kind >= JQ_NV_ARTISTS; }
static inline int jq_is_album(int kind) { return kind == JQ_ALBUM || kind == JQ_NV_ALBUM; }
static inline int jq_is_artists(int kind) { return kind == JQ_ARTISTS || kind == JQ_NV_ARTISTS; }
static inline int jq_is_playlists(int kind) { return kind == JQ_PLAYLISTS || kind == JQ_NV_PLAYLISTS; }
static inline int jq_is_tracks(int kind) { return kind == JQ_POPULAR || kind == JQ_GENRE || kind == JQ_TOP || kind == JQ_ALBUM || kind == JQ_PLAYLIST || kind == JQ_SEARCH || jq_is_au(kind)
                                                  || kind == JQ_NV_ALBUM || kind == JQ_NV_PLAYLIST || kind == JQ_NV_STARRED || kind == JQ_NV_SEARCH; }
static inline int jq_child(int kind)                      /* page ouverte en touchant une ligne d'une page de fiches */
{
    if (jq_is_nv(kind)) return kind == JQ_NV_GENRES ? JQ_NV_GENRE : kind == JQ_NV_ARTISTS ? JQ_NV_ARTIST : kind == JQ_NV_PLAYLISTS ? JQ_NV_PLAYLIST : JQ_NV_ALBUM;
    return kind == JQ_ARTISTS ? JQ_ARTIST : kind == JQ_PLAYLISTS ? JQ_PLAYLIST : JQ_ALBUM;
}

jpage_t *jm_page(int kind, uint32_t id, const char *tag);   /* page en memoire, ou demande lancee ; jamais NULL */
jpage_t *jm_peek(int kind, uint32_t id, const char *tag);   /* page en memoire ou NULL, sans rien demander */
void     jm_retry(int kind, uint32_t id, const char *tag);
void     jm_more(int kind, uint32_t id, const char *tag);
/* Recherche libre : jm_page(JQ_SEARCH, 0, texte). Une seule demande (« search » du service, titres, artistes et albums par
 * pertinence et popularite) ; les artistes et albums sont deduits des titres recus (les requetes par nom d'artiste ou
 * d'album repondent en 1 a 14 s, celle des titres en 0,3 s). */
int      jm_poll(void);                                      /* 1 : une page a change */
void     jm_cancel(void);                                    /* abandonne la demande en cours */

/* Tri d'une page : jm_sort_n renvoie 0 quand la page n'en a pas. Le choix vaut pour toutes les pages du meme genre (par
 * exemple tous les genres de Jamendo), il est garde dans DATA_DIR/online_sort ; en changer vide les pages de ce genre. */
int      jm_sort_n(int kind);
const char *jm_sort_name(int kind, int i);
const char *jm_sort_short(int kind, int i);              /* nom court (pastille de l'en-tete) */
int      jm_sort_get(int kind);
void     jm_sort_set(int kind, int i);

int      jm_has_key(void);
void     jm_key_reload(void);                                /* l'identifiant a change */
void     jm_forget(int kind);                                /* oublie les pages de ce genre (kind < 0 : toutes) */
/* adresse du fichier d'un titre (redirection du service) ; 0 si ok. Ne jamais la journaliser : elle porte l'identifiant. */
int      jm_file_url(const char *track_id, int mp3, int download, char *out, size_t n);

/* Audius : adresse du flux MP3 d'un titre (« au:<id> » sans le prefixe) ; 0 si ok. Redirigee par le service vers un serveur de contenu. */
int      au_stream_url(const char *track_id, char *out, size_t n);

int      jm_thumb(const char *img_url, uint16_t *dst);       /* TH_PX : 1 rempli, 0 en route, -1 pas d'image */
void     jm_art_request(const char *img_url);                 /* pochette de l'ecran de lecture */
int      jm_art_ready(const char *img_url);
const char *jm_art_file(void);                               /* COVER_PX x COVER_PX RGB565 */
void     jm_img_clear(void);                                  /* efface les vignettes */
unsigned jm_img_rev(void);                                    /* augmente quand une image arrive */
#endif
