/* netfile.h : lecture d'un morceau distant de duree connue (Jamendo). Un fil recoit, un fil decode ; le moteur audio ne
 * fait que prendre les trames pretes et n'attend jamais le reseau. Aucune fonction d'ici ne bloque.
 * Avance rapide : demande HTTP « Range » a la position estimee, puis calage sur la trame (position exacte en FLAC,
 * approchee en MP3). Apres une coupure, la reception reprend a l'octet suivant. */
#ifndef NETFILE_H
#define NETFILE_H
#include <stdint.h>

typedef struct nf nf_t;
typedef struct {
    int state;                           /* SS_* de stream.h */
    int fmt, bits;
    uint32_t start_ms;                   /* position reelle du premier echantillon rendu */
    int ended;                           /* tout a ete rendu */
    int failed;                          /* abandon : plus rien ne viendra */
    int gone;                            /* le service refuse ce titre : passer au suivant */
    int downloaded;                      /* le fichier est entierement recu : on peut preparer le suivant */
    int slow;                            /* FLAC illisible ou reseau trop faible : a reprendre en MP3 */
} nfinfo_t;

nf_t    *nf_open(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3);
/* meme chose, quand l'adresse « mp3 » est un transcodage a la volee : taille inconnue, mais debit constant (kbit/s), ce qui
 * permet de viser une position */
nf_t    *nf_open_cbr(const char *url_flac, const char *url_mp3, uint32_t start_ms, uint32_t dur_ms, int mp3, int kbps);
/* fichier d'un autre format que FLAC / MP3 (WAV, AAC, ALAC, OGG, WMA...) : lu en acces aleatoire, positionnement exact (start_ms) */
nf_t    *nf_open_ff(const char *url, uint32_t start_ms, uint32_t dur_ms);
unsigned nf_rate(nf_t *s);                               /* 0 : pas encore de trames pretes */
unsigned nf_read(nf_t *s, int *out, unsigned n);         /* trames stereo S24 pretes ; 0 si rien */
void     nf_info(nf_t *s, nfinfo_t *o);
void     nf_close(nf_t *s);                              /* se libere tout seul quand ses fils ont fini */
#endif
