/* ffdec.h : decodeur FFmpeg minimal pour les formats autres que FLAC / MP3 / WAV */
#ifndef FFDEC_H
#define FFDEC_H
#include <stdint.h>
#include <stddef.h>
#include "dsp.h"

typedef struct ffd ffd_t;
typedef struct {
    int fmt;                                   /* FMT_* */
    unsigned rate, ch, bits, trackno, disc, year;
    int kbps;
    uint32_t dur_ms;
    char title[160], artist[160], album[160], aartist[160], genre[96];
} ffinfo_t;

int      ffd_probe(const char *path, ffinfo_t *o);                 /* etiquettes + parametres (scan) ; 0 ok */
uint8_t *ffd_cover(const char *path, size_t *len);                 /* pochette integree (malloc) ou NULL */
ffd_t   *ffd_open(const char *path, ffinfo_t *o, rg_t *rg);        /* NULL si illisible */
/* meme chose pour un fichier lu par fonctions (rd : octets lus, 0 = fin, <0 = echec ; sk : positionnement, whence 0x10000 = taille) */
ffd_t   *ffd_open_io(void *u, int (*rd)(void *, uint8_t *, int), int64_t (*sk)(void *, int64_t, int), ffinfo_t *o, rg_t *rg);
unsigned ffd_read(ffd_t *d, int *out, unsigned n);                 /* trames stereo S24 (conteneur 32 bits), ou DSD brut apres ffd_raw */
unsigned ffd_raw(ffd_t *d);                                        /* DSD sans conversion : renvoie l'horloge DSD (Hz), 0 si impossible */
void     ffd_seek(ffd_t *d, uint64_t frame);
void     ffd_close(ffd_t *d);
int      ffd_lyrics(const char *path, char *out, size_t n);        /* paroles des etiquettes FFmpeg : UTF-8, NUL final, tronque a n-1 ; longueur, 0 = aucune */
#endif
