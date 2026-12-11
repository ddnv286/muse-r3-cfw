/* themeuser.h : themes personnels (9 couleurs choisies + texte sur accent deduit), calculs de couleur et fichier.
 * Aucune dependance a LVGL. */
#ifndef THEMEUSER_H
#define THEMEUSER_H
#include <stdint.h>
#include "themes.h"

#define TH_USER_MAX 8
#define TH_NAME 24
enum { TK_BG, TK_SF, TK_SFHI, TK_TX, TK_TX2, TK_ACC, TK_ACCPR, TK_SEP, TK_ERR, TK_N };
typedef struct { char name[TH_NAME]; uint32_t c[TK_N]; } thuser_t;

void  tu_from_theme(const hb_theme_t *t, thuser_t *u);        /* copie (le nom est celui du theme) */
void  tu_blank(thuser_t *u);                                   /* point de depart « de zero » */
void  tu_to_theme(const thuser_t *u, hb_theme_t *t);          /* t->name pointe dans u */
void  tu_derive(thuser_t *u, int token);   /* apres changement du fond, du texte ou de l'accent : recalcule les teintes liees */
float tu_contrast(uint32_t a, uint32_t b);                    /* rapport WCAG, 1 a 21 */
const char *tu_warning(const thuser_t *u, int *blocking);     /* NULL : lisible. blocking : interface inutilisable */
uint32_t tu_hsv(float h, float s, float v);                    /* h 0..360, s et v 0..1 */
void  tu_to_hsv(uint32_t c, float *h, float *s, float *v);
int   tu_load(const char *path, thuser_t *out, int max);      /* nombre lu */
int   tu_save(const char *path, const thuser_t *u, int n);    /* 0 : ecrit (remplacement atomique) */
#endif
