/* theme.h: colour tokens, shared LVGL styles, live switch (see design/THEMES.md).
 * No widget has a literal colour: it carries a role style; theme_set() rewrites the colours of the styles.
 * Index of a theme: 0..HB_NTHEMES-1 built in (themes.h), then HB_NTHEMES+k for the k-th personal theme (themeuser.h). */
#ifndef THEME_H
#define THEME_H
#include "lvgl.h"
#include "themes.h"
#include "themeuser.h"

/* fill roles (background) */
enum { F_BG, F_SF, F_SFHI, F_ACC, F_ACCPR, F_SEP, F_ERR, F_TX, F_TX2, F_N };
/* text roles */
enum { T_TX, T_TX2, T_ACC, T_ON, T_ERR, T_N };

void theme_init(int persisted);          /* value of theme_persist_id(); unknown: HB_DEFAULT */
void theme_set(int idx);                 /* live switch (redraws everything) */
void theme_set_gray(int on);             /* debug mode: same tokens in shades of grey */
int  theme_index(void);
int  theme_persist_id(void);             /* what is saved: the index of a built-in theme, 100+k for a personal one */
int  theme_count(void);                  /* built in + personal */
const hb_theme_t *theme_get(int idx);
int  theme_is_gray(void);
const hb_theme_t *theme_cur(void);       /* active theme (grey variant if on) */
int  theme_user_store(int k, const thuser_t *t);   /* k < 0: adds. Returns k, or -1 (full, cannot write) */
void theme_user_remove(int k);                     /* the active theme deleted: back to HB_DEFAULT */
void theme_fill(lv_obj_t *o, int role, lv_style_selector_t sel);   /* background = role (replaces the previous one) */
void theme_unfill(lv_obj_t *o, lv_style_selector_t sel);              /* removes any role background (transparent) */
void theme_text(lv_obj_t *o, int role);                            /* text colour = role */
void theme_pressed(lv_obj_t *o, int role);                         /* background in the PRESSED state */
#endif
