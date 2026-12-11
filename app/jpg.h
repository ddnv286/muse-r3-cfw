/* jpg.h : decodage JPEG reduit : « baseline » par TJpgDec (1/2, 1/4, 1/8), progressif par un decodeur qui ne garde que les basses
 * frequences (1/4, 1/8). La memoire suit la taille REDUITE. Les PNG et les cas non pris en charge restent a stb_image. */
#ifndef JPG_H
#define JPG_H
#include <stddef.h>
#include <stdint.h>
/* renvoie un tampon RGB888 (a liberer par free) dont le petit cote vaut au moins min_side si l'image le permet ;
 * NULL si ce n'est pas un JPEG pris en charge (CMJN, arithmetique, corrompu...) ou plus de memoire.
 * Un progressif est rendu au 1/4 ou au 1/8 si cela donne au moins les 3/4 de min_side, sinon NULL (stb) */
uint8_t *jpg_decode_scaled(const uint8_t *img, size_t len, int min_side, int *w, int *h);
#endif
