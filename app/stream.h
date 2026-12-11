/* stream.h : lecture d'une radio en direct. Un fil recoit, un fil decode ; le moteur audio ne fait que prendre les trames
 * pretes et n'attend jamais le reseau. Aucune fonction d'ici ne bloque. */
#ifndef STREAM_H
#define STREAM_H

#define STREAM_QUALS 3

typedef struct stream stream_t;
enum { SS_CONNECT = 1, SS_BUFFER, SS_PLAY, SS_RECONNECT, SS_OFFLINE, SS_FAILED };   /* SS_FAILED : abandon apres 3 minutes */
typedef struct {
    int state;
    int quality;                         /* adresse en service (0 = la meilleure) */
    int fmt, bits;                       /* FMT_* du flux decode */
    unsigned title_rev;                  /* augmente a chaque nouveau titre entendu */
    char title[200];                     /* « Artiste - Titre » (metadonnees ICY), vide si la station n'en envoie pas */
    char art[160];                       /* adresse de la pochette (StreamUrl, Radio Paradise), vide sinon */
} sinfo_t;

stream_t *stream_start(const char *const *urls, int n, const unsigned *bps);   /* adresses de la meilleure a la plus legere ; bps : octets/s de chacune (0 : inconnu) */
unsigned  stream_rate(stream_t *s);                          /* cadence des trames pretes (0 : pas encore) */
unsigned  stream_read(stream_t *s, int *out, unsigned n);    /* trames stereo S24 pretes ; 0 si rien */
void      stream_info(stream_t *s, sinfo_t *o);
void      stream_stop(stream_t *s);                          /* le flux se libere tout seul quand ses fils ont fini */
#endif
