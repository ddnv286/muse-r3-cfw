/* theme.h : jetons de couleur, styles LVGL partages, bascule a chaud (voir design/THEMES.md).
 * Aucun widget n'a de couleur litterale : il porte un style de role ; theme_set() reecrit les couleurs des styles.
 * Index d'un theme : 0..HB_NTHEMES-1 integres (themes.h), puis HB_NTHEMES+k pour le k-ieme theme personnel (themeuser.h). */
#ifndef THEME_H
#define THEME_H
#include "lvgl.h"
#include "themes.h"
#include "themeuser.h"

/* roles de remplissage (fond) */
enum { F_BG, F_SF, F_SFHI, F_ACC, F_ACCPR, F_SEP, F_ERR, F_TX, F_TX2, F_N };
/* roles de texte */
enum { T_TX, T_TX2, T_ACC, T_ON, T_ERR, T_N };

void theme_init(int persisted);          /* valeur de theme_persist_id() ; inconnue : HB_DEFAULT */
void theme_set(int idx);                 /* bascule a chaud (redessine tout) */
void theme_set_gray(int on);             /* mode debug : memes jetons en niveaux de gris */
int  theme_index(void);
int  theme_persist_id(void);             /* ce qu'on enregistre : l'index d'un integre, 100+k pour un theme personnel */
int  theme_count(void);                  /* integres + personnels */
const hb_theme_t *theme_get(int idx);
int  theme_is_gray(void);
const hb_theme_t *theme_cur(void);       /* theme actif (variante grise si active) */
int  theme_user_store(int k, const thuser_t *t);   /* k < 0 : ajoute. Rend k, ou -1 (plein, ecriture impossible) */
void theme_user_remove(int k);                     /* le theme actif supprime : retour a HB_DEFAULT */
void theme_fill(lv_obj_t *o, int role, lv_style_selector_t sel);   /* fond = role (remplace le precedent) */
void theme_unfill(lv_obj_t *o, lv_style_selector_t sel);              /* retire tout fond de role (transparent) */
void theme_text(lv_obj_t *o, int role);                            /* couleur de texte = role */
void theme_pressed(lv_obj_t *o, int role);                         /* fond en etat PRESSED */
#endif
