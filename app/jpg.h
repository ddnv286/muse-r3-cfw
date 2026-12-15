/* jpg.h: reduced JPEG decoding: baseline through TJpgDec (1/2, 1/4, 1/8), progressive through a decoder that only keeps the low
 * frequencies (1/4, 1/8). The memory follows the REDUCED size. PNG and unsupported cases stay with stb_image. */
#ifndef JPG_H
#define JPG_H
#include <stddef.h>
#include <stdint.h>
/* returns an RGB888 buffer (to be freed with free) whose small side is at least min_side if the picture allows it;
 * NULL if it is not a supported JPEG (CMYK, arithmetic, corrupted...) or out of memory.
 * A progressive one is rendered at 1/4 or 1/8 if that gives at least 3/4 of min_side, otherwise NULL (stb) */
uint8_t *jpg_decode_scaled(const uint8_t *img, size_t len, int min_side, int *w, int *h);
#endif
