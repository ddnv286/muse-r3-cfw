/* browse.h : annuaire Radio Browser (https://api.radio-browser.info), interroge en tache de fond. */
#ifndef BROWSE_H
#define BROWSE_H

#define RB_MAX 60                           /* stations par recherche */
typedef struct { char uuid[40], name[80], url[300], codec[8], cc[3]; int bitrate; } rbst_t;
enum { RB_IDLE, RB_BUSY, RB_OK, RB_OFFLINE, RB_ERR };

/* tag et pays peuvent etre vides ; les plus ecoutees d'abord. Annule la recherche precedente. */
void rb_search(const char *tag, const char *cc, int lossless, int min_kbps);
/* recherche par nom (au plus RB_FIND_MAX, les plus ecoutees d'abord) ; renvoie un jeton : rb_token() le rend tant que les resultats
 * sont les siens (une autre recherche les remplace). Annule la precedente. */
#define RB_FIND_MAX 20
unsigned rb_find(const char *name);
unsigned rb_token(void);
void rb_cancel(void);                       /* oublie la recherche et libere les resultats */
int  rb_state(void);
int  rb_count(void);
int  rb_get(int i, rbst_t *out);            /* 1 si i existe */
unsigned rb_rev(void);                      /* augmente a chaque changement d'etat */
void rb_click(const char *uuid);            /* signale une ecoute, comme le demande l'annuaire */
#endif
