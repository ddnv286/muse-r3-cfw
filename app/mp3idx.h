/* mp3idx.h : position en octets d'une trame MP3, par simple lecture des en-tetes. dr_mp3 sans table decode tout depuis le
 * debut a chaque saut (plusieurs dizaines de secondes sur le R3). Un seul fil (audio) : le dernier fichier reste en memoire. */
#ifndef MP3IDX_H
#define MP3IDX_H
#include <stdint.h>
#define MP3IDX_LEAD 16               /* trames decodees avant la cible : remplit le reservoir de bits (comme dr_mp3) */
/* start : octet de la premiere trame audio ; pcm : trame PCM visee, delai de l'encodeur compris.
 * 0 : *byte = octet de la trame *first, *frame = trame qui contient pcm (first <= frame), *spf = trames PCM par trame MP3.
 * -1 : flux irregulier ou fin de fichier atteinte avant la cible -> l'appelant garde la methode lente. */
int mp3idx_find(const char *path, uint64_t start, uint64_t pcm, uint64_t *byte, uint64_t *first, uint64_t *frame, unsigned *spf);
void mp3idx_drop(void);
#endif
