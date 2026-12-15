/* picfit.h: scales an RGB picture to the size of the screen, in RGB565 (screensaver). */
#ifndef PICFIT_H
#define PICFIT_H
#include <stdint.h>
/* rgb (w x h, 3 bytes per pixel) -> out (W x H). The picture fills the area and overflows a little (a 9:20 phone wallpaper
 * loses some of its top and bottom); a wide picture that would lose more than a third, or a very tall strip, is shown whole, centred, on bands of the colour of its edge when that edge is plain, black otherwise. */
void pic_fit(const uint8_t *rgb, int w, int h, uint16_t *out, int W, int H);
/* enlarges an RGB565 square (cover) without a staircase effect */
void pic_up565(const uint16_t *s, int sw, uint16_t *d, int dw);
#endif
