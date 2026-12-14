/* lyrics.h : paroles (LRC synchronise ou texte brut) : analyse et recherche de ligne. Pur C, sans LVGL ni FFmpeg. */
#pragma once
#include <stddef.h>
#include <stdint.h>

#define LYR_MAX 65536   /* texte copie, NUL final compris ; au-dela : tronque */
#define LYR_MAX_LINES 1000   /* lignes gardees (une etiquette LVGL chacune) : les premieres du fichier, ou les premieres par le temps si synchronise */

typedef struct { uint32_t t_ms; const char *text; } lyr_line_t;   /* t_ms = 0 pour des paroles non synchronisees */
typedef struct { int synced; int n; lyr_line_t *lines; char *buf; } lyr_t;  /* buf possede tout le texte */

/* 0 = au moins une ligne non vide ; -1 = rien (out remis a zero) */
int  lyr_parse(const char *text, size_t len, lyr_t *out);
/* synchronise : indice de la derniere ligne avec t_ms <= pos_ms, -1 avant la premiere ; non synchronise : -1 */
int  lyr_line_at(const lyr_t *l, uint32_t pos_ms);
/* sans danger sur un lyr_t a zero ; le laisse a zero */
void lyr_free(lyr_t *l);

/* texte des paroles de l'etiquette du fichier (USLT MP3/WAV, LYRICS/UNSYNCEDLYRICS FLAC, sinon FFmpeg), format reconnu par le contenu.
   UTF-8, NUL final, tronque a n-1 octets ; renvoie la longueur, 0 = aucune ou fichier illisible. */
int  lyr_read_tag(const char *path, char *out, size_t n);
/* lyr_read_tag dans un tampon LYR_MAX (tas) puis lyr_parse ; 0 = ok, -1 = rien (out a zero) */
int  lyr_load(const char *path, lyr_t *out);
