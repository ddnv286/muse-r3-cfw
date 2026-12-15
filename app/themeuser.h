/* themeuser.h: personal themes (9 chosen colours + text on accent deduced), colour computations and file.
 * No dependency on LVGL. */
#ifndef THEMEUSER_H
#define THEMEUSER_H
#include <stdint.h>
#include "themes.h"

#define TH_USER_MAX 8
#define TH_NAME 24
enum { TK_BG, TK_SF, TK_SFHI, TK_TX, TK_TX2, TK_ACC, TK_ACCPR, TK_SEP, TK_ERR, TK_N };
typedef struct { char name[TH_NAME]; uint32_t c[TK_N]; } thuser_t;

void  tu_from_theme(const hb_theme_t *t, thuser_t *u);        /* copy (the name is the one of the theme) */
void  tu_blank(thuser_t *u);                                   /* starting point "from scratch" */
void  tu_to_theme(const thuser_t *u, hb_theme_t *t);          /* t->name points into u */
void  tu_derive(thuser_t *u, int token);   /* after a change of the background, text or accent: computes the linked shades again */
float tu_contrast(uint32_t a, uint32_t b);                    /* WCAG ratio, 1 to 21 */
const char *tu_warning(const thuser_t *u, int *blocking);     /* NULL: readable. blocking: unusable interface */
uint32_t tu_hsv(float h, float s, float v);                    /* h 0..360, s and v 0..1 */
void  tu_to_hsv(uint32_t c, float *h, float *s, float *v);
int   tu_load(const char *path, thuser_t *out, int max);      /* number read */
int   tu_save(const char *path, const thuser_t *u, int n);    /* 0: written (atomic replacement) */
#endif
