/* picfit.h : met une image RGB a la taille de l'ecran, en RGB565 (economiseur d'ecran). */
#ifndef PICFIT_H
#define PICFIT_H
#include <stdint.h>
/* rgb (w x h, 3 octets par pixel) -> out (W x H). L'image remplit la zone et deborde un peu (un fond d'ecran de telephone 9:20
 * perd du haut et du bas) ; une image large dont plus d'un tiers serait perdu, ou une bande tres haute, est montree entiere, centree, sur des bandes de la couleur de son bord quand celui-ci est uni, noires sinon. */
void pic_fit(const uint8_t *rgb, int w, int h, uint16_t *out, int W, int H);
/* agrandit un carre RGB565 (pochette) sans effet d'escalier */
void pic_up565(const uint16_t *s, int sw, uint16_t *d, int dw);
#endif
