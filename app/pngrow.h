/* pngrow.h: PNG decoding line by line, reduced at the same time (mean of k x k pixels). The memory follows the REDUCED size:
 * a 5568 x 3132 wallpaper fits in ~1.7 MB instead of ~100 MB with stb_image. */
#ifndef PNGROW_H
#define PNGROW_H
#include <stddef.h>
#include <stdint.h>
/* returns an RGB888 buffer (to be freed with free) whose small side is at least min_side if the picture allows it; transparency
 * is laid on black. NULL: not a PNG, interlaced (stb takes care of it), corrupted, result larger than max_out bytes, memory */
uint8_t *png_decode_scaled(const uint8_t *img, size_t len, int min_side, size_t max_out, int *w, int *h);
#endif
