/* pngrow.h : decodage PNG ligne par ligne, reduit en meme temps (moyenne de k x k pixels). La memoire suit la taille REDUITE :
 * un fond d'ecran de 5568 x 3132 tient dans ~1,7 Mo au lieu de ~100 Mo avec stb_image. */
#ifndef PNGROW_H
#define PNGROW_H
#include <stddef.h>
#include <stdint.h>
/* renvoie un tampon RGB888 (a liberer par free) dont le petit cote vaut au moins min_side si l'image le permet ; la transparence
 * est posee sur du noir. NULL : pas un PNG, entrelace (stb s'en charge), corrompu, resultat de plus de max_out octets, memoire */
uint8_t *png_decode_scaled(const uint8_t *img, size_t len, int min_side, size_t max_out, int *w, int *h);
#endif
