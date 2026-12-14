/* lyrics.h : paroles (LRC synchronise ou texte brut) : analyse et recherche de ligne. Pur C, sans LVGL ni FFmpeg. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LYR_MAX 65536   /* texte copie, NUL final compris ; au-dela : tronque */

typedef struct { uint32_t t_ms; const char *text; } lyr_line_t;   /* t_ms = 0 pour des paroles non synchronisees */
typedef struct { int synced; int n; lyr_line_t *lines; char *buf; } lyr_t;  /* buf possede tout le texte */

/* 0 = au moins une ligne non vide ; -1 = rien (out remis a zero) */
int  lyr_parse(const char *text, size_t len, lyr_t *out);
/* synchronise : indice de la derniere ligne avec t_ms <= pos_ms, -1 avant la premiere ; non synchronise : -1 */
int  lyr_line_at(const lyr_t *l, uint32_t pos_ms);
/* sans danger sur un lyr_t a zero ; le laisse a zero */
void lyr_free(lyr_t *l);
